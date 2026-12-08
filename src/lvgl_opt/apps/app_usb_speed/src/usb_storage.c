#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "usb_storage.h"
#include "usb_mounts.h"
#include "usb_link.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <unistd.h>

static bool block_source(const usb_speed_device_t * device,
                         unsigned int * major_id, unsigned int * minor_id)
{
    struct stat st;
    if(strncmp(device->source, "/dev/", 5) || stat(device->source, &st) || !S_ISBLK(st.st_mode))
        return false;
    *major_id = major(st.st_rdev);
    *minor_id = minor(st.st_rdev);
    return true;
}

static bool resolve_usb_block(const usb_speed_device_t * device, char * resolved)
{
    char link[128];
    unsigned int major_id = device->major_id, minor_id = device->minor_id;
    snprintf(link, sizeof(link), "/sys/dev/block/%u:%u", major_id, minor_id);
    if(realpath(link, resolved) && usb_mount_sysfs_is_usb(resolved)) return true;
    /* FUSE/ntfs-3g mounts have virtual filesystem IDs: use their block source. */
    if(!block_source(device, &major_id, &minor_id)) return false;
    snprintf(link, sizeof(link), "/sys/dev/block/%u:%u", major_id, minor_id);
    return realpath(link, resolved) && usb_mount_sysfs_is_usb(resolved);
}

static bool mount_stats(usb_speed_device_t * device)
{
    struct stat st;
    struct statvfs fs;
    if(!strcmp(device->mount_path, "/") || stat(device->mount_path, &st) ||
       major(st.st_dev) != device->major_id || minor(st.st_dev) != device->minor_id ||
       statvfs(device->mount_path, &fs)) return false;
    device->free_bytes = (uint64_t)fs.f_bavail * fs.f_frsize;
    device->read_only |= (fs.f_flag & ST_RDONLY) != 0;
    return true;
}

int usb_storage_scan(usb_speed_device_t * devices, size_t capacity,
                     char * error, size_t error_size)
{
    if(error_size) error[0] = '\0';
    FILE * mounts = fopen("/proc/self/mountinfo", "r");
    if(!mounts) {
        snprintf(error, error_size, "Read mounted devices: %s", strerror(errno));
        return -1;
    }
    char * line = NULL;
    size_t allocated = 0, count = 0;
    while(getline(&line, &allocated, mounts) >= 0) {
        usb_speed_device_t candidate;
        char resolved[USB_SPEED_PATH_MAX];
        if(!usb_mount_parse(line, &candidate) || !resolve_usb_block(&candidate, resolved) ||
           !mount_stats(&candidate)) continue;
        bool duplicate = false;
        for(size_t i = 0; i < count; ++i) {
            if(devices[i].major_id == candidate.major_id &&
               devices[i].minor_id == candidate.minor_id) duplicate = true;
        }
        if(!duplicate && count < capacity) {
            candidate.link_kbps = usb_link_read_kbps(resolved);
            devices[count++] = candidate;
        }
    }
    bool failed = ferror(mounts) != 0;
    free(line);
    fclose(mounts);
    if(failed) {
        snprintf(error, error_size, "Could not finish reading mounted devices.");
        return -1;
    }
    return (int)count;
}

bool usb_storage_still_mounted(const usb_speed_device_t * wanted)
{
    if(!wanted || !wanted->mount_id) return false;
    FILE * mounts = fopen("/proc/self/mountinfo", "r");
    if(!mounts) return false;
    char * line = NULL;
    size_t allocated = 0;
    bool found = false;
    while(getline(&line, &allocated, mounts) >= 0) {
        usb_speed_device_t device;
        char resolved[USB_SPEED_PATH_MAX];
        if(usb_mount_parse(line, &device) && device.mount_id == wanted->mount_id &&
           !strcmp(device.mount_path, wanted->mount_path) &&
           device.major_id == wanted->major_id && device.minor_id == wanted->minor_id &&
           resolve_usb_block(&device, resolved) && mount_stats(&device) && !device.read_only) {
            found = true;
            break;
        }
    }
    free(line);
    fclose(mounts);
    return found;
}
