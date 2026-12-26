#!/system/bin/sh
pkill -f board_temp_feed.sh 2>/dev/null
/system/bin/rmmod k90_fan_gears 2>/dev/null
