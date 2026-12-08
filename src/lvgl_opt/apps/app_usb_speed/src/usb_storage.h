#ifndef USB_STORAGE_H
#define USB_STORAGE_H

#include "usb_speed.h"

int usb_storage_scan(usb_speed_device_t * devices, size_t capacity, char * error, size_t error_size);
/* The system handles mounting. Verify the selected mount before writing. */
bool usb_storage_still_mounted(const usb_speed_device_t * device);

#endif
