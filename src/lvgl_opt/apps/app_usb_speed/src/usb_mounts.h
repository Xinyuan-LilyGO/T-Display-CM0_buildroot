#ifndef USB_MOUNTS_H
#define USB_MOUNTS_H

#include "usb_speed.h"

/* Pure helpers shared with the mount-table regression tests. */
bool usb_mount_parse(const char * line, usb_speed_device_t * device);
bool usb_mount_sysfs_is_usb(const char * path);

#endif
