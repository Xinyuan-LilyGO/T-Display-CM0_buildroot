#!/bin/sh

set -eu

BOARD_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
PREBUILT_DIR="${BOARD_DIR}/kernel/prebuilt"
BOOT_DIR="${PREBUILT_DIR}/boot"
RPI_FIRMWARE_DIR="${BINARIES_DIR}/rpi-firmware"
GENIMAGE_CFG="${BOARD_DIR}/genimage.cfg"

require_file()
{
    if [ ! -s "$1" ]; then
        echo "Missing required boot file: $1" >&2
        exit 1
    fi
}

require_file "${BOOT_DIR}/zImage"
require_file "${BOOT_DIR}/bcm2710-rpi-cm0.dtb"
require_file "${RPI_FIRMWARE_DIR}/bootcode.bin"
require_file "${RPI_FIRMWARE_DIR}/start.elf"
require_file "${RPI_FIRMWARE_DIR}/fixup.dat"
require_file "${BINARIES_DIR}/rootfs.ext4"

install -m 0644 "${BOOT_DIR}/zImage" "${BINARIES_DIR}/zImage"
install -m 0644 "${BOOT_DIR}/bcm2710-rpi-cm0.dtb" \
    "${BINARIES_DIR}/bcm2710-rpi-cm0.dtb"
install -m 0644 "${BOARD_DIR}/config.txt" \
    "${RPI_FIRMWARE_DIR}/config.txt"
install -m 0644 "${BOARD_DIR}/cmdline.txt" \
    "${RPI_FIRMWARE_DIR}/cmdline.txt"

mkdir -p "${RPI_FIRMWARE_DIR}/overlays"
cp -a "${BOOT_DIR}/overlays/." "${RPI_FIRMWARE_DIR}/overlays/"

GENIMAGE_TMP="$(mktemp -d "${BUILD_DIR}/genimage.cm0lite.XXXXXX")"
trap 'rm -rf "${GENIMAGE_TMP}"' EXIT

"${HOST_DIR}/bin/genimage" \
    --rootpath "${TARGET_DIR}" \
    --tmppath "${GENIMAGE_TMP}" \
    --inputpath "${BINARIES_DIR}" \
    --outputpath "${BINARIES_DIR}" \
    --config "${GENIMAGE_CFG}"
