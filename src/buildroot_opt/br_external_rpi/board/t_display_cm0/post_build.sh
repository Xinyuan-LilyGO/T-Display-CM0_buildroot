#!/bin/sh

set -eu

TARGET_DIR="${1:?Buildroot target directory is required}"
BOARD_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
PREBUILT_DIR="${BOARD_DIR}/kernel/prebuilt"
KERNEL_RELEASE_FILE="${PREBUILT_DIR}/kernel.release"

if [ ! -s "${KERNEL_RELEASE_FILE}" ]; then
    echo "Missing kernel release file: ${KERNEL_RELEASE_FILE}" >&2
    exit 1
fi

KERNEL_RELEASE="$(tr -d '\r\n' < "${KERNEL_RELEASE_FILE}")"
case "${KERNEL_RELEASE}" in
    ""|*[!A-Za-z0-9._+-]*)
        echo "Invalid kernel release: ${KERNEL_RELEASE}" >&2
        exit 1
        ;;
esac

MODULES_DIR="${PREBUILT_DIR}/rootfs/lib/modules/${KERNEL_RELEASE}"
if [ ! -d "${MODULES_DIR}" ]; then
    echo "Missing kernel modules directory: ${MODULES_DIR}" >&2
    exit 1
fi

mkdir -p "${TARGET_DIR}/lib/modules"
rm -rf "${TARGET_DIR}/lib/modules/${KERNEL_RELEASE}"
cp -a "${MODULES_DIR}" "${TARGET_DIR}/lib/modules/"

if [ -d "${PREBUILT_DIR}/rootfs/lib/firmware" ]; then
    mkdir -p "${TARGET_DIR}/lib/firmware"
    cp -a "${PREBUILT_DIR}/rootfs/lib/firmware/." \
        "${TARGET_DIR}/lib/firmware/"
fi

if [ -n "${HOST_DIR:-}" ] && [ -x "${HOST_DIR}/sbin/depmod" ]; then
    DEPMOD="${HOST_DIR}/sbin/depmod"
elif [ -n "${HOST_DIR:-}" ] && [ -x "${HOST_DIR}/bin/depmod" ]; then
    DEPMOD="${HOST_DIR}/bin/depmod"
elif command -v depmod >/dev/null 2>&1; then
    DEPMOD="$(command -v depmod)"
else
    echo "depmod was not found; install kmod on the Ubuntu host" >&2
    exit 1
fi

"${DEPMOD}" -a -b "${TARGET_DIR}" "${KERNEL_RELEASE}"

echo "Installed kernel modules for ${KERNEL_RELEASE}"
