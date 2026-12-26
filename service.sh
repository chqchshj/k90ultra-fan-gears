#!/system/bin/sh
# 开机加载风扇档位模块，并按 /data/adb/k90ultra_fan.conf 应用四档转速。
# conf 四行：档位1（静谧） 档位2（平衡） 档位3（高速强冷） 档位4（狂暴）
MODDIR=${0%/*}
CONF=/data/adb/k90ultra_fan.conf
PARAM=/sys/module/k90_fan_gears/parameters

i=0
while [ $i -lt 40 ]; do
    [ -d /sys/module/mca_pwm_fan ] && [ -d /sys/devices/platform/soc/soc:xiaomi_fan ] && break
    sleep 1
    i=$((i + 1))
done

# 与本模块互斥：cap 模块会改写档位表，先卸载它
[ -d /sys/module/k90_fan_cap ] && /system/bin/rmmod k90_fan_cap 2>/dev/null

[ -d /sys/module/k90_fan_gears ] || /system/bin/insmod "$MODDIR/k90_fan_gears.ko" 2>/dev/null
sleep 1
[ -w "$PARAM/gear1_rpm" ] || exit 0

[ -f "$CONF" ] || printf '12000\n14000\n16000\n19800\n' > "$CONF"

set -- $(cat "$CONF")
[ -n "$1" ] && echo "$1" > "$PARAM/gear1_rpm"
[ -n "$2" ] && echo "$2" > "$PARAM/gear2_rpm"
[ -n "$3" ] && echo "$3" > "$PARAM/gear3_rpm"
[ -n "$4" ] && echo "$4" > "$PARAM/gear4_rpm"
# 板温补写：本机 mi_thermald 不写 board_sensor_temp，PowerKeeper 的智能调频曲线读它，
# 由 quiet_therm 主板热敏补上（5 秒一次）
if [ -f "$MODDIR/board_temp_feed.sh" ]; then
    setsid sh "$MODDIR/board_temp_feed.sh" >/dev/null 2>&1 &
fi

# 状态栏监控需要持续刷新，MIUI 默认会在内核层冻结它：省电策略设为“无限制”
content update --uri content://com.miui.powerkeeper.configure/userTable \
    --bind bgControl:s:noRestrict --where "pkgName='com.k90ultra.monitor'" >/dev/null 2>&1 || true

# 开机后系统把风扇置于关闭态，这里按上次选择的档位恢复（1–4）
MODE=$(settings get secure k90_fan_policy 2>/dev/null)
case "$MODE" in
    1|2|3|4) echo "$MODE" > /sys/devices/platform/soc/soc:xiaomi_fan/target_level ;;
esac

# 开机自启为可选项：应用里打开后才会生成 /data/adb/k90ultra_autostart
# MIUI 会拦截应用自身的开机广播，所以由 root 直接拉起它的前台服务
if [ -f /data/adb/k90ultra_autostart ]; then
    setsid sh -c '
        i=0
        while [ $i -lt 40 ]; do
            if [ "$(getprop sys.boot_completed)" = "1" ] && [ -z "$(pidof com.k90ultra.monitor)" ]; then
                am start-foreground-service -n com.k90ultra.monitor/.MonitorService >/dev/null 2>&1
            fi
            sleep 15
            [ -n "$(pidof com.k90ultra.monitor)" ] && break
            i=$((i + 1))
        done
    ' >/dev/null 2>&1 &
fi

# 系统在开机后还会再下发一次“关闭”，45 秒后补一次
sleep 45
MODE=$(settings get secure k90_fan_policy 2>/dev/null)
case "$MODE" in
    1|2|3|4)
        [ "$(cat /sys/devices/platform/soc/soc:xiaomi_fan/target_level 2>/dev/null)" = "0" ] && \
            echo "$MODE" > /sys/devices/platform/soc/soc:xiaomi_fan/target_level
        ;;
esac
exit 0
