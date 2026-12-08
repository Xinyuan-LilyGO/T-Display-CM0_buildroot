#!/bin/sh

set -eu

DISK=/dev/mmcblk0
PART=/dev/mmcblk0p2
PART_NAME=mmcblk0p2
DISK_NAME=mmcblk0
DONE=/etc/.rootfs-resized
PENDING=/etc/.rootfs-resize-pending
FAILED=/etc/.rootfs-resize-failed

log()
{
    echo "resize-rootfs: $*"
}

[ -b "${PART}" ] || exit 0
if [ -e "${DONE}" ] || [ -e "${FAILED}" ]; then
    exit 0
fi

FSTYPE="$(awk '$2 == "/" { print $3; exit }' /proc/mounts)"
if [ "${FSTYPE}" != ext4 ]; then
    log "root filesystem is ${FSTYPE:-unknown}; expected ext4"
    exit 0
fi

SFDISK="$(command -v sfdisk || true)"
FDISK="$(command -v fdisk || true)"
RESIZE2FS="$(command -v resize2fs || true)"
if [ -z "${SFDISK}" ] && [ -z "${FDISK}" ]; then
    log "sfdisk or fdisk is required"
    exit 1
fi
if [ -z "${RESIZE2FS}" ]; then
    log "resize2fs is required"
    exit 1
fi

START="$(cat "/sys/class/block/${PART_NAME}/start")"
DISK_SECTORS="$(cat "/sys/class/block/${DISK_NAME}/size")"
PART_SECTORS="$(cat "/sys/class/block/${PART_NAME}/size")"
CURRENT_END=$((START + PART_SECTORS))

if [ "${CURRENT_END}" -lt "${DISK_SECTORS}" ]; then
    if [ -e "${PENDING}" ]; then
        log "partition size is unchanged after reboot; refusing another reboot"
        touch "${FAILED}"
        exit 1
    fi

    log "expanding ${PART} partition"

    if [ -n "${SFDISK}" ]; then
        # Keep the existing start sector and extend p2 to the end of the disk.
        NEW_SIZE=$((DISK_SECTORS - START))
        printf '%s,%s,83\n' "${START}" "${NEW_SIZE}" |
            "${SFDISK}" --no-reread -N 2 "${DISK}"
    else
        INPUT="$(mktemp /tmp/resize-rootfs.XXXXXX)"
        trap 'rm -f "${INPUT}"' EXIT

        # With fdisk, accepting the default first sector preserves p2's
        # existing start, and the default last sector uses the card end.
        cat >"${INPUT}" <<'EOF'
d
2
n
p
2


t
2
83
w
EOF

        "${FDISK}" "${DISK}" <"${INPUT}"
    fi
    touch "${PENDING}"
    sync
    log "partition table updated; rebooting"
    systemctl reboot
    exit 0
fi

log "expanding ext4 filesystem on ${PART}"
"${RESIZE2FS}" "${PART}"
rm -f "${PENDING}" "${FAILED}"
touch "${DONE}"
log "root filesystem expansion complete"

