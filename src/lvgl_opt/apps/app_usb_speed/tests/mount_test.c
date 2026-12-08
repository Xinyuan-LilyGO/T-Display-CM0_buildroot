#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "usb_mounts.h"

int main(void)
{
    usb_speed_device_t device;
    assert(usb_mount_parse("36 25 8:17 / /media/USB\\040Drive rw,relatime shared:2 - vfat /dev/sdb1 rw,errors=remount-ro\n", &device));
    assert(device.mount_id == 36 && device.major_id == 8 && device.minor_id == 17);
    assert(!strcmp(device.mount_path, "/media/USB Drive"));
    assert(!strcmp(device.source, "/dev/sdb1"));
    assert(!device.read_only);
    assert(usb_mount_parse("37 25 8:1 / /mnt/usb ro - ext4 /dev/sda1 rw\n", &device));
    assert(device.read_only);
    assert(usb_mount_parse("37 25 8:1 / /mnt/usb rw - ext4 /dev/sda1 ro\n", &device));
    assert(device.read_only);
    assert(!usb_mount_parse("37 25 8:1 / /mnt/usb rw", &device));
    assert(!usb_mount_parse("37 25 8:1x / /mnt/usb rw - ext4 /dev/sda1 rw", &device));
    assert(!usb_mount_parse("37 25 8:1 / /mnt/usb\\000oops rw - ext4 /dev/sda1 rw", &device));
    assert(usb_mount_parse("37 25 8:1 / /mnt/back\\134slash\\011tab rw - ext4 /dev/sda1 rw", &device));
    assert(!strcmp(device.mount_path, "/mnt/back\\slash\ttab"));
    assert(usb_mount_sysfs_is_usb("/sys/devices/platform/usb1/1-1/host0/block/sda/sda1"));
    assert(usb_mount_sysfs_is_usb("/sys/devices/pci/usb12/12-2/block/sda"));
    assert(!usb_mount_sysfs_is_usb("/sys/devices/platform/mmc_host/mmc0/block/mmcblk0"));
    assert(!usb_mount_sysfs_is_usb("/sys/devices/usb_controller/notusb1/block/sda"));
    assert(!usb_mount_sysfs_is_usb("/sys/devices/usb1fake/block/sda"));
    puts("Mount parsing and USB detection passed.");
    return 0;
}
