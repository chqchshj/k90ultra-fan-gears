#!/usr/bin/env bash
# Build k90_fan_gears.ko and package the flashable module zip.
#
#   KERNEL_SRC=/path/to/android15-6.6 ./build.sh          # build .ko
#   ./build.sh zip                                        # package zip only
#
# KERNEL_SRC must be an Android GKI 6.6 tree built for the same KMI
# (android15-8) as the device kernel; LLVM=1 is assumed.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
cd "$here"

pkg_zip() {
  ver=$(sed -n 's/^version=//p' module.prop | tr -d '\r')
  mkdir -p dist
  out="dist/k90ultra_fan_gears-${ver}.zip"
  rm -f "$out"
  zip -r -q "$out" module.prop service.sh uninstall.sh k90_fan_gears.ko board_temp_feed.sh bin webroot META-INF
  echo "packaged: $out"
}

case "${1:-}" in
  zip)
    pkg_zip
    exit 0
    ;;
esac

if [ -z "${KERNEL_SRC:-}" ]; then
  echo "usage: KERNEL_SRC=/path/to/kernel ./build.sh   (or ./build.sh zip)" >&2
  exit 1
fi

make -C "$KERNEL_SRC" M="$here/src" ARCH=arm64 LLVM=1 modules
cp -f "$here/src/k90_fan_gears.ko" "$here/k90_fan_gears.ko"
echo "built: $here/k90_fan_gears.ko"
pkg_zip
