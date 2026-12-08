#ifndef USB_SPEED_H
#define USB_SPEED_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USB_SPEED_MAX_DEVICES 16
#define USB_SPEED_PATH_MAX 4096
#define USB_SPEED_MIB (UINT64_C(1024) * 1024)

typedef struct {
    char mount_path[USB_SPEED_PATH_MAX];
    char source[USB_SPEED_PATH_MAX];
    char filesystem[64];
    unsigned int major_id, minor_id;
    unsigned long mount_id;
    uint64_t free_bytes;
    /* Negotiated USB link rate, not file throughput. Zero means unavailable. */
    uint32_t link_kbps;
    bool read_only;
} usb_speed_device_t;

typedef enum {
    USB_SPEED_IDLE, USB_SPEED_PREPARING, USB_SPEED_WRITING, USB_SPEED_SYNCING,
    USB_SPEED_READING, USB_SPEED_DONE, USB_SPEED_CANCELLED, USB_SPEED_ERROR
} usb_speed_phase_t;

typedef struct {
    usb_speed_phase_t phase;
    bool running;
    bool write_complete, read_complete;
    uint64_t total_bytes, write_bytes, read_bytes;
    double write_mib_s, read_mib_s, elapsed_seconds;
    char message[256];
} usb_speed_status_t;

/* Only system-mounted USB storage is offered. */
int usb_speed_scan(usb_speed_device_t * devices, size_t capacity,
                   char * error, size_t error_size);
bool usb_speed_start(const usb_speed_device_t * device, uint64_t bytes,
                     char * error, size_t error_size);
void usb_speed_poll(usb_speed_status_t * status);
void usb_speed_cancel(void);
void usb_speed_shutdown(void);

#endif
