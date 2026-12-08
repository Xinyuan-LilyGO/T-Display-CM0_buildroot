#ifndef USB_LINK_H
#define USB_LINK_H

#include <stddef.h>
#include <stdint.h>

/* resolved_block_path is the canonical sysfs path of the selected block device.
 * Stop at its nearest USB device; never borrow an upstream hub's speed. */
uint32_t usb_link_read_kbps(const char * resolved_block_path);
void usb_link_format(uint32_t kbps, char * text, size_t size);

#endif
