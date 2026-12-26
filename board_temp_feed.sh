#!/system/bin/sh
# 本机 mi_thermald 不写 /sys/class/thermal/thermal_message/board_sensor_temp，
# 导致 PowerKeeper 的智能调频曲线读到的板温一直是 0。
# 这里把主板热敏 quiet_therm 的读数补写进去，5 秒一次。
while true; do
    t=""
    for z in /sys/class/thermal/thermal_zone*; do
        if [ "$(cat "$z/type" 2>/dev/null)" = "quiet_therm" ]; then
            t=$(cat "$z/temp" 2>/dev/null)
            break
        fi
    done
    case "$t" in
        ''|*[!0-9]*) ;;
        *)
            cur=$(cat /sys/class/thermal/thermal_message/board_sensor_temp 2>/dev/null)
            if [ "$cur" != "$t" ]; then
                echo "$t" > /sys/class/thermal/thermal_message/board_sensor_temp 2>/dev/null
            fi
            ;;
    esac
    sleep 5
done
