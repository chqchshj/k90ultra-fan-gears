// SPDX-License-Identifier: GPL-2.0-only
/*
 * k90_fan_gears.c - per-gear RPM override for the Redmi K90 Ultra (warsaw)
 *                   vendor fan driver (mca_pwm_fan).
 *
 * The module looks up the platform device "soc:xiaomi_fan", checks that the
 * bound driver is the expected build of mca_pwm_fan, then rewrites the
 * driver's internal gear table (5 entries of {duty, rpm}) and target RPM.
 *
 * Parameters (in /sys/module/k90_fan_gears/parameters/):
 *   gear1_rpm .. gear4_rpm  rw 0600  target RPM of gear 1..4
 *                                    0 = keep the stock value, otherwise
 *                                    6000..24000
 *   table                   ro 0400  "duty:rpm ..." snapshot of the table
 *   target_rpm              ro 0400  RPM the driver is currently targeting
 *
 * NOTE: the original v1.5 source was never published.  This file is a
 * reconstruction from the shipped k90_fan_gears.ko disassembly (see README).
 * The layout constants below mirror the private struct of mca_pwm_fan.ko
 * from vendor_dlkm of build 6.6.118-ab16143355.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/mutex.h>
#include <linux/pwm.h>
#include <linux/workqueue.h>
#include <linux/string.h>
#include <linux/errno.h>
#include <linux/types.h>

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Per-gear RPM override for the K90 Ultra fan driver");
MODULE_AUTHOR("local");

#define FAN_DEV_NAME		"soc:xiaomi_fan"

/*
 * struct module.build_id is at offset 0x50 in the vendor kernel's struct
 * module (verified against /sys/kernel/btf/vmlinux).  Access it by offset so
 * the module still builds if the field is named differently.
 */
#define MODULE_BUILD_ID_OFF	0x50
#define FAN_BUILD_ID_LEN	20

/* build id of the mca_pwm_fan.ko this module is validated against */
static const u8 expected_fan_build_id[FAN_BUILD_ID_LEN] = {
	0x1b, 0xb7, 0x4a, 0x10, 0x1b, 0xbc, 0x83, 0x92, 0xc1, 0x5d,
	0x6d, 0xdc, 0x74, 0x6f, 0xa2, 0x63, 0x5c, 0x82, 0x0b, 0x16,
};

#define FAN_PWM_PERIOD_NS	0x682b	/* 26667 ns = 37.5 kHz */

struct fan_gear_entry {
	u32 duty;
	u32 rpm;
};

/*
 * Private context of the vendor mca_pwm_fan driver (dev->driver_data).
 * Only the fields we touch are named; padding reproduces the offsets.
 */
struct fan_ctx {
	u8  pad0[0x20];
	struct mutex lock;		/* 0x20 */
	u8  pad1[0x70 - 0x20 - sizeof(struct mutex)];
	struct pwm_chip *pwm;		/* 0x70 */
	struct pwm_state pwm_state;	/* 0x78 */
	u8  enabled;			/* 0x90 */
	u8  detect_enabled;		/* 0x91 */
	u8  pad2[0x94 - 0x92];
	u32 field_94;			/* 0x94 */
	u32 cur_duty;			/* 0x98 */
	u8  pad3[0xac - 0x9c];
	u32 level;			/* 0xac */
	u32 target_level;		/* 0xb0 */
	u32 target_rpm;			/* 0xb4 */
	u8  pad4[0xbc - 0xb8];
	u32 reset_counter;		/* 0xbc */
	u8  pad5[0x104 - 0xc0];
	struct fan_gear_entry table[5];	/* 0x104 */
	struct delayed_work work;	/* 0x130 */
};

static_assert(offsetof(struct fan_ctx, lock) == 0x20);
static_assert(offsetof(struct fan_ctx, pwm) == 0x70);
static_assert(offsetof(struct fan_ctx, pwm_state) == 0x78);
static_assert(offsetof(struct fan_ctx, enabled) == 0x90);
static_assert(offsetof(struct fan_ctx, detect_enabled) == 0x91);
static_assert(offsetof(struct fan_ctx, cur_duty) == 0x98);
static_assert(offsetof(struct fan_ctx, level) == 0xac);
static_assert(offsetof(struct fan_ctx, target_level) == 0xb0);
static_assert(offsetof(struct fan_ctx, target_rpm) == 0xb4);
static_assert(offsetof(struct fan_ctx, reset_counter) == 0xbc);
static_assert(offsetof(struct fan_ctx, table) == 0x104);
static_assert(offsetof(struct fan_ctx, work) == 0x130);

/* requested[0] is unused; requested[1..4] hold the four gear RPMs */
static int requested[5] = { 0, 12000, 14000, 16000, 19800 };

/* stock table the driver starts with (duty, rpm) */
static struct fan_gear_entry table[5] = {
	{ 0, 0 },
	{ 51, 12000 },
	{ 65, 14000 },
	{ 73, 16000 },
	{ 98, 19800 },
};

static int configure_fan(int validate_only, int ignore_error, int *out_rpm);

/* duty for an arbitrary RPM, piecewise linear through the stock points */
static u32 duty_from_rpm(u32 rpm)
{
	if (rpm < 12001)
		return max_t(u32, 8, rpm * 51 / 12000);
	if (rpm <= 14000)
		return 51 + (rpm - 12000) * (65 - 51) / (14000 - 12000);
	if (rpm <= 16000)
		return 65 + (rpm - 14000) * (73 - 65) / (16000 - 14000);
	if (rpm <= 19800)
		return 73 + (rpm - 16000) * (98 - 73) / (19800 - 16000);
	return 98 + min_t(u32, 2, (rpm - 19800) * 2 / (24000 - 19800));
}

static void build_table(struct fan_gear_entry *out)
{
	static const struct fan_gear_entry stock[5] = {
		{ 0, 0 }, { 51, 12000 }, { 65, 14000 },
		{ 73, 16000 }, { 98, 19800 },
	};
	int i;

	out[0].duty = 0;
	out[0].rpm = 0;
	for (i = 1; i < 5; i++) {
		u32 rpm = requested[i];

		if (!rpm) {
			out[i] = stock[i];
		} else {
			out[i].rpm = rpm;
			out[i].duty = duty_from_rpm(rpm);
		}
	}
}

/*
 * If the gear being edited is the one the fan is running right now, and the
 * new duty is lower than the current duty while the new target RPM is not
 * higher, apply the new duty immediately instead of waiting for the driver's
 * next level change.
 */
static int retune_running_fan(struct fan_ctx *ctx, u32 level,
			      struct fan_gear_entry entry)
{
	u32 cur_duty = ctx->cur_duty;
	u32 cur_rpm = ctx->target_rpm;
	u32 new_rpm = entry.rpm;
	u32 new_duty = entry.duty;
	struct pwm_state state;
	u32 lvl;
	int ret;

	if (!level)
		return 0;
	if (cur_rpm == new_rpm)
		return 0;
	if (!ctx->detect_enabled)
		return 0;
	if (!cur_duty)
		return 0;
	if (ctx->pwm_state.enabled != 1)
		return -EIO;
	if (cur_duty > 100)
		return -EIO;

	if (cur_rpm <= new_rpm) {
		if (cur_duty <= new_duty)
			return 0;
	} else if (cur_duty < new_duty) {
		return 0;
	}
	if (cur_duty == new_duty)
		return 0;
	if (cur_rpm < new_rpm)
		return 0;

	lvl = ctx->target_level;
	if (lvl == 100)
		lvl = ctx->level;
	if (lvl >= 5)
		lvl = 0;
	if (lvl != level)
		return 0;

	state = ctx->pwm_state;
	state.duty_cycle = state.period * new_duty / 100;
	ret = pwm_apply_state(ctx->pwm, &state);
	if (ret)
		return ret;
	ctx->pwm_state.duty_cycle = state.duty_cycle;
	ctx->cur_duty = new_duty;
	return 0;
}

static int configure_fan(int validate_only, int ignore_error, int *out_rpm)
{
	struct device *dev;
	struct device_driver *drv;
	struct module *owner;
	struct fan_ctx *ctx;
	struct fan_gear_entry new_table[5];
	u32 lvl, rpm;
	int err = 0;
	int i;

	dev = bus_find_device(&platform_bus_type, NULL, FAN_DEV_NAME,
			      device_match_name);
	if (!dev)
		return -ENODEV;

	mutex_lock(&dev->mutex);

	drv = dev->driver;
	if (!drv) {
		err = -ENODEV;
		goto out_dev;
	}
	owner = drv->owner;
	if (!owner) {
		err = -ENODEV;
		goto out_dev;
	}
	if (memcmp((u8 *)owner + MODULE_BUILD_ID_OFF, expected_fan_build_id,
		   FAN_BUILD_ID_LEN)) {
		err = -ENODEV;
		goto out_dev;
	}
	ctx = dev->driver_data;
	if (!ctx) {
		err = -ENODEV;
		goto out_dev;
	}

	mutex_lock(&ctx->lock);

	if (!ctx->enabled || !ctx->pwm ||
	    ctx->pwm_state.period != FAN_PWM_PERIOD_NS) {
		err = -ENODEV;
		goto out_ctx;
	}
	for (i = 0; i < 5; i++) {
		if (ctx->table[i].duty != table[i].duty ||
		    ctx->table[i].rpm != table[i].rpm) {
			err = -ENODEV;
			goto out_ctx;
		}
	}

	if (validate_only) {
		err = 0;
		if (out_rpm)
			*out_rpm = ctx->target_rpm;
		goto out_ctx;
	}

	build_table(new_table);

	lvl = (ctx->target_level == 100) ? ctx->level : ctx->target_level;
	if (lvl >= 5)
		lvl = 0;
	err = retune_running_fan(ctx, lvl, new_table[lvl]);
	if (err && !ignore_error)
		goto out_ctx;

	for (i = 0; i < 5; i++) {
		ctx->table[i] = new_table[i];
		table[i] = new_table[i];
	}

	lvl = (ctx->target_level == 100) ? ctx->level : ctx->target_level;
	if (lvl >= 5)
		lvl = 0;
	rpm = ctx->table[lvl].rpm;
	if (rpm != ctx->target_rpm) {
		ctx->target_rpm = rpm;
		ctx->reset_counter = 0;
		if (rpm && ctx->detect_enabled)
			queue_delayed_work_on(WORK_CPU_UNBOUND, system_wq,
					      &ctx->work, 125);
	}
	err = 0;

out_ctx:
	mutex_unlock(&ctx->lock);
out_dev:
	mutex_unlock(&dev->mutex);
	put_device(dev);
	return err;
}

/* name -> index 1..4, or -EINVAL for an unknown parameter */
static int gear_index(const struct kernel_param *kp)
{
	if (!strcmp(kp->name, "gear1_rpm"))
		return 1;
	if (!strcmp(kp->name, "gear2_rpm"))
		return 2;
	if (!strcmp(kp->name, "gear3_rpm"))
		return 3;
	if (!strcmp(kp->name, "gear4_rpm"))
		return 4;
	return -EINVAL;
}

static int set_gear(const char *val, const struct kernel_param *kp)
{
	int idx = gear_index(kp);
	int old, v, ret;

	ret = kstrtoint(val, 10, &v);
	if (idx < 0)
		return -EINVAL;
	if (ret)
		return ret;
	if (v != 0 && (v < 6000 || v > 24000))
		return -EINVAL;

	old = requested[idx];
	requested[idx] = v;
	ret = configure_fan(0, 0, NULL);
	if (ret)
		requested[idx] = old;
	return ret;
}

static int get_gear(char *buf, const struct kernel_param *kp)
{
	int idx = gear_index(kp);

	if (idx < 0)
		return -EINVAL;
	return scnprintf(buf, PAGE_SIZE, "%u\n", requested[idx]);
}

static int get_table(char *buf, const struct kernel_param *kp)
{
	int i;

	for (i = 0; i < 5; i++)
		scnprintf(buf + i * 12, 13, "%u:%u ", table[i].rpm,
			  table[i].duty);
	buf[60] = '\n';
	buf[61] = '\0';
	return 61;
}

static int get_target(char *buf, const struct kernel_param *kp)
{
	int rpm = 0;
	int ret;

	ret = configure_fan(1, 0, &rpm);
	if (ret)
		return ret;
	return scnprintf(buf, PAGE_SIZE, "%u\n", rpm);
}

static const struct kernel_param_ops gear_ops = {
	.set = set_gear,
	.get = get_gear,
};
static const struct kernel_param_ops table_ops = {
	.get = get_table,
};
static const struct kernel_param_ops target_ops = {
	.get = get_target,
};

module_param_cb(gear1_rpm, &gear_ops, NULL, 0600);
module_param_cb(gear2_rpm, &gear_ops, NULL, 0600);
module_param_cb(gear3_rpm, &gear_ops, NULL, 0600);
module_param_cb(gear4_rpm, &gear_ops, NULL, 0600);
module_param_cb(table, &table_ops, NULL, 0400);
module_param_cb(target_rpm, &target_ops, NULL, 0400);

static int __init k90_fan_init(void)
{
	/* validate the driver and context, apply nothing */
	return configure_fan(1, 0, NULL);
}

static void __exit k90_fan_exit(void)
{
	requested[1] = 12000;
	requested[2] = 14000;
	requested[3] = 16000;
	requested[4] = 19800;
	configure_fan(0, 1, NULL);
}

module_init(k90_fan_init);
module_exit(k90_fan_exit);
