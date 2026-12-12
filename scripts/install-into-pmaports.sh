#!/bin/sh
# Раскладывает пакеты этого репозитория в checkout pmaports.
#   ./scripts/install-into-pmaports.sh ~/pmaports
set -eu

HERE=$(cd -- "$(dirname -- "$0")/.." && pwd)

if [ $# -ne 1 ]; then
	echo "usage: $0 <путь к checkout pmaports>" >&2
	exit 2
fi
DST=$1

for d in device temp; do
	[ -d "$DST/$d" ] || { echo "ошибка: $DST/$d не найден — это не pmaports?" >&2; exit 1; }
done

for pkg in device-balmuda-x01a linux-balmuda-x01a firmware-balmuda-x01a; do
	mkdir -p "$DST/device/testing/$pkg"
	cp -a "$HERE/device/testing/$pkg/." "$DST/device/testing/$pkg/"
	echo "device/testing/$pkg"
done

for pkg in libcamera plasma-mobile; do
	mkdir -p "$DST/temp/$pkg"
	cp -a "$HERE/temp/$pkg/." "$DST/temp/$pkg/"
	echo "temp/$pkg"
done

cat <<'EOF'

Дальше:
  1. Соберите ядро и положите x01a-kernel.tar в device/testing/linux-balmuda-x01a/
  2. Подготовьте прошивки (docs/FIRMWARE.md)
  3. pmbootstrap checksum linux-balmuda-x01a firmware-balmuda-x01a
  4. pmbootstrap build --arch aarch64 linux-balmuda-x01a firmware-balmuda-x01a device-balmuda-x01a
EOF
