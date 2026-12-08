#include "usb_mounts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool decode_path(char * out, size_t size, const char * in, size_t length)
{
    size_t used = 0;
    for(size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)in[i];
        if(c == '\\' && i + 3 < length && in[i + 1] >= '0' && in[i + 1] <= '7' &&
           in[i + 2] >= '0' && in[i + 2] <= '7' && in[i + 3] >= '0' && in[i + 3] <= '7') {
            unsigned int value = (unsigned int)(in[i + 1] - '0') * 64 +
                                 (unsigned int)(in[i + 2] - '0') * 8 + (in[i + 3] - '0');
            if(value == 0 || value > 255) return false;
            c = (unsigned char)value;
            i += 3;
        }
        if(used + 1 >= size) return false;
        out[used++] = (char)c;
    }
    out[used] = '\0';
    return true;
}

static bool token(const char ** cursor, char * out, size_t size)
{
    const char * start = *cursor;
    while(*start == ' ') ++start;
    const char * end = start;
    while(*end && *end != ' ' && *end != '\n') ++end;
    if(end == start) return false;
    *cursor = end;
    return decode_path(out, size, start, (size_t)(end - start));
}

static bool option_present(const char * options, const char * wanted)
{
    size_t length = strlen(wanted);
    for(const char * p = options; *p;) {
        const char * end = strchr(p, ',');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        if(n == length && strncmp(p, wanted, n) == 0) return true;
        if(!end) break;
        p = end + 1;
    }
    return false;
}

bool usb_mount_parse(const char * line, usb_speed_device_t * device)
{
    char field[USB_SPEED_PATH_MAX], extra;
    memset(device, 0, sizeof(*device));
    if(!token(&line, field, sizeof(field)) ||
       sscanf(field, "%lu%c", &device->mount_id, &extra) != 1 || device->mount_id == 0) return false;
    if(!token(&line, field, sizeof(field))) return false; /* parent */
    if(!token(&line, field, sizeof(field)) ||
       sscanf(field, "%u:%u%c", &device->major_id, &device->minor_id, &extra) != 2) return false;
    if(!token(&line, field, sizeof(field))) return false; /* root within filesystem */
    if(!token(&line, device->mount_path, sizeof(device->mount_path)) || device->mount_path[0] != '/')
        return false;
    if(!token(&line, field, sizeof(field))) return false;
    device->read_only = option_present(field, "ro");
    do {
        if(!token(&line, field, sizeof(field))) return false;
    } while(strcmp(field, "-") != 0);
    if(!token(&line, device->filesystem, sizeof(device->filesystem)) ||
       !token(&line, device->source, sizeof(device->source)) ||
       !token(&line, field, sizeof(field))) return false;
    device->read_only |= option_present(field, "ro");
    return true;
}

bool usb_mount_sysfs_is_usb(const char * path)
{
    /* Match a complete usbN component, not a disk name containing "usb". */
    const char * p = path;
    while((p = strstr(p, "/usb")) != NULL) {
        p += 4;
        const char * digits = p;
        while(*p >= '0' && *p <= '9') ++p;
        if(p > digits && (*p == '/' || *p == '\0')) return true;
    }
    return false;
}
