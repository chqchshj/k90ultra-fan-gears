# K90 Ultra 风扇档位模块（k90ultra_fan_gears）

REDMI K90 至尊版（`warsaw` / `M332BF`）的内核模块 + WebUI，用来改写 `mca_pwm_fan` 驱动的四档目标转速，并配置智能调频温度曲线。

> 这个模块原本**没有公开仓库**（`module.prop` 的 `author=local`，GitHub 上也搜不到源码），所以这里不是 fork，而是从 v1.5 的成品 `.ko` 反汇编重建了源码、补上 v1.6 的修复后建的自有仓库。

## 当前状态（v1.9，versionCode 10）

- 适用：REDMI K90 至尊版（warsaw / M332BF），HyperOS 4 / Android 17，内核 `6.6.118-android15-8-g0908354dac1b-ab16143355-4k`
- 对照的厂商风扇驱动：`/vendor_dlkm/lib/modules/mca_pwm_fan.ko`，build-id `1bb74a101bbc8392c15d6ddc746fa2635c820b16`
- 模块参数（`/sys/module/k90_fan_gears/parameters/`）：`gear1_rpm`..`gear4_rpm`（rw 0600）、`table`（ro）、`target_rpm`（ro）

### v1.9 改动

6. **手动切档位后让系统温控接管**：原来 WebUI 的“手动切换档位”只写 `/sys/devices/platform/soc/soc:xiaomi_fan/target_level`，PowerKeeper 内部 `FanStateHandler` 的 currentLevel 不会更新（它只在进程启动时从 target_level 读一次）。结果：手动切到强冷后 PowerKeeper 仍以为在 0 档，温度降下来也不会把它降回去，手动档位会一直保持。现在点档位后会重启 PowerKeeper，让它重新读取 target_level 作为 currentLevel，之后的智能调频曲线从该档位继续判断（实测：手动 3 档、板温下降 2.5°C 后 `down level: 3->0`，target_level 回到 0）。

### v1.8 改动

5. **修复“当前转速”显示 2 RPM**：驱动 `mca_pwm_fan` 在 probe 和上电时把 `real_speed` 置为 `2`，表示“转速检测未就绪”（`pwm_fan_power_on` 里 `mov w8,#2`，`speed_dynamic_adjust_work_func` 也把 2 当未就绪处理），不是真实转速。WebUI 现在把 `2` 显示为 `–`；0 或 >40000 仍显示 `0 RPM`。

### v1.7 改动

3. **修复“应用曲线”不生效**：WebUI 的“应用曲线”原先只写 `settings put global k90_fan_curve` 并重启 PowerKeeper；反编译 PowerKeeper 后确认 `FanStateHandler` 读的是它自己 SimpleSettings 里的 `fan_state_group`（`/data/data/com.miui.powerkeeper/databases/user_configure.db` 的 `misc` 表），并不读那个 global 设置。现在改为用模块自带的 `bin/fan_curve_set` 直接写库，再重启 PowerKeeper。
4. **补写板温**：`mi_thermald` 在这台机器上不写 `/sys/class/thermal/thermal_message/board_sensor_temp`，PowerKeeper 的智能调频曲线读它，板温一直是 0。新增 `board_temp_feed.sh`（`service.sh` 开机拉起），每 5 秒把主板热敏 `quiet_therm` 的温度写入该节点。

### v1.6 改动

1. **修复“应用失败”**：`k90_fan_gears.ko` 的 `configure_fan()` 会校验 `mca_pwm_fan.ko` 的 build-id，原版硬编码的是另一版内核的 build-id（`ad6d52ad…ea24ef69`），与当前驱动不匹配就返回 `-ENODEV`，insmod 失败，WebUI 报 `失败：insmod_failed`。已改为当前驱动的 build-id。
2. **修复“板温检测不到”**：WebUI 读的 `/sys/class/thermal/thermal_message/board_sensor_temp` 在这台机器上全系统为空（`mi_thermald` 没有写这个节点）。`refresh()` 改为：该节点为空或非数字时退回主板热敏 `quiet_therm` 的 `thermal_zone*/temp`，再退 `display_therm_temp`。

## 目录

```
module.prop            模块信息
service.sh             开机加载 ko、按 /data/adb/k90ultra_fan.conf 应用四档转速
uninstall.sh           卸载时 rmmod
webroot/index.html     模块 WebUI（SukiSU / KernelSU 模块页「打开」）
k90_fan_gears.ko       预编译内核模块（与 src/ 对应，已修正 build-id）
board_temp_feed.sh     板温补写脚本（quiet_therm -> board_sensor_temp，5 秒一次）
bin/fan_curve_set      写 PowerKeeper 曲线配置的小工具（预编译 ARM64，链接系统 libsqlite.so）
src/k90_fan_gears.c    内核模块源码（从 v1.5 .ko 反汇编重建）
src/fan_curve_set.c    写 user_configure.db 的 misc.fan_state_group 的小工具源码
src/Makefile           obj-m += k90_fan_gears.o
build.sh               编译 + 打包刷入 zip
META-INF/...           Magisk/KernelSU 模块安装脚本
archive/               原版 v1.5 k90_fan_gears.ko（备查）
```

## 安装

- 刷入：`./build.sh zip` 生成 `dist/k90ultra_fan_gears-v1.6.zip`，在 KernelSU / Magisk 里直接安装。
- 手动：
  ```
  adb push module.prop service.sh uninstall.sh k90_fan_gears.ko webroot /data/local/tmp/m/
  adb shell su -c 'mkdir -p /data/adb/modules/k90ultra_fan_gears && cp -r /data/local/tmp/m/* /data/adb/modules/k90ultra_fan_gears/'
  ```
- 配置文件：`/data/adb/k90ultra_fan.conf`，四行分别是档位 1–4 的目标转速（默认 `12000 / 14000 / 16000 / 19800`）。

## 重新编译

需要一份与设备 KMI（android15-8）一致的 Android GKI 6.6 内核源码树（带 `Module.symvers`）：

```
KERNEL_SRC=/path/to/android15-6.6 ./build.sh
```

- 源码里的 `expected_fan_build_id` 必须与当前系统的 `mca_pwm_fan.ko` 一致，否则 insmod 会报 `No such device`（`-ENODEV`）。查看驱动 build-id：
  ```
  adb shell su -c 'cat /vendor_dlkm/lib/modules/mca_pwm_fan.ko' > mca_pwm_fan.ko
  readelf -n mca_pwm_fan.ko | grep 'Build ID'
  ```
- `struct fan_ctx` 的偏移量（0x20 / 0x70 / 0x78 / 0x90 / 0xac / 0xb4 / 0x104 / 0x130）来自对当前 `mca_pwm_fan.ko` 的反汇编，编译时用 `static_assert(offsetof(...))` 校验；换驱动版本时先核对偏移。
- `src/k90_fan_gears.c` 是按 v1.5 二进制逐函数重建的，逻辑与行为对齐；本轮修复直接改的是预编译 `.ko` 的立即数（build-id），仓库里的 `k90_fan_gears.ko` 即修正后的成品。

## 曲线（智能调频）实现说明

- PowerKeeper 的 `FanStateHandler` 在 `updateConfig` 时从 SimpleSettings 读 `fan_state_group`，格式：
  `{"funcSwitch":"true","senerioConfig":{"target":{"1":"1","-1":"1#35:33,...","0":"..."},"other":{...}},"gameThermal":{...}}`；
  `-1` 分支是智能调频曲线，每项 `档位#升档温度:降档温度`（单位 °C）。
- `fan_curve_set` 写库时带 5 秒 busy timeout；写完后重启 PowerKeeper 才会重新加载。WebUI 的“应用曲线/恢复原厂”都走这个工具。
- `content call` 的 `--extra value:s:<json>` 因为 CLI 按 `:` 切分无法传 JSON，所以没用它。
- 重新编译 `fan_curve_set`（需要 NDK 和设备上的 `/system/lib64/libsqlite.so`）：
  ```
  adb pull /system/lib64/libsqlite.so .
  $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android34-clang \
      -O2 -s -o bin/fan_curve_set src/fan_curve_set.c -L. -lsqlite
  ```
- 转速实测（2026-12-26）：档位 1/2/3/4 的 `real_speed` 分别约 11533 / 14182 / 16683 / 20013（对应目标 12000 / 14000 / 17000 / 19800，误差 ±4% 内），停转后为 0；状态切换瞬间会出现占位值 2。
- 实测（2026-12-26）：写 4 档曲线 35/39/41/43 后重启 PowerKeeper，日志显示
  `scene=other, mode=-1, config=1#35:33,2#39:37,3#41:39,4#43:41`；把曲线临时改成 29/30/31/32、板温约 30.2°C 时，
  `FanStateHandler` 打出 `up level: 0->2 ... setting 0->2`，`target_level=2`，`real_speed≈14182`、`target_rpm=14000`（对应档位表 gear2=14000），确认生效。

## 许可

GPL-2.0-only（内核模块，`MODULE_LICENSE("GPL")`）。
