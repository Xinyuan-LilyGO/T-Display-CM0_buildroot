#include "usb_link.h"
#include "usb_speed.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static bool digits(const char ** text)
{
    const char * start = *text;
    while(**text >= '0' && **text <= '9') ++*text;
    return start != *text;
}

static bool usb_device_name(const char * name)
{
    /* Linux USB device names: 1-2, 1-2.3, etc. Interfaces have a colon suffix. */
    if(!digits(&name) || *name++ != '-' || !digits(&name)) return false;
    while(*name == '.') { ++name; if(!digits(&name)) return false; }
    return !*name;
}

static bool root_hub_name(const char * name)
{
    if(strncmp(name, "usb", 3)) return false;
    name += 3;
    return digits(&name) && !*name;
}

static bool is_usb_device_directory(const char * path)
{
    char file_path[USB_SPEED_PATH_MAX + 16], line[256];
    snprintf(file_path, sizeof(file_path), "%s/uevent", path);
    FILE * file = fopen(file_path, "r");
    if(!file) return false;
    bool found = false;
    while(fgets(line, sizeof(line), file)) {
        line[strcspn(line, "\r\n")] = 0;
        if(!strcmp(line, "DEVTYPE=usb_device")) { found = true; break; }
    }
    fclose(file);
    return found;
}

static uint32_t parse_speed(const char * text)
{
    /* sysfs uses Mbps with a decimal point (e.g. 1.5). Parse without locale. */
    while(isspace((unsigned char)*text)) ++text;
    if(*text < '0' || *text > '9') return 0;
    uint64_t whole = 0, fraction = 0;
    while(*text >= '0' && *text <= '9') {
        whole = whole * 10 + (unsigned int)(*text++ - '0');
        if(whole > UINT32_MAX / 1000) return 0;
    }
    if(*text == '.') {
        unsigned int place = 100;
        ++text;
        if(*text < '0' || *text > '9') return 0;
        while(*text >= '0' && *text <= '9') {
            if(!place) return 0;
            fraction += (unsigned int)(*text++ - '0') * place;
            place /= 10;
        }
    }
    while(isspace((unsigned char)*text)) ++text;
    uint64_t kbps = whole * 1000 + fraction;
    return !*text && kbps <= UINT32_MAX ? (uint32_t)kbps : 0;
}

uint32_t usb_link_read_kbps(const char * resolved_block_path)
{
    char path[USB_SPEED_PATH_MAX];
    if(!resolved_block_path || strlen(resolved_block_path) >= sizeof(path)) return 0;
    snprintf(path, sizeof(path), "%s", resolved_block_path);
    for(char * slash; (slash = strrchr(path, '/')) != NULL; *slash = 0) {
        const char * name = slash + 1;
        if(root_hub_name(name)) return 0;
        if(!usb_device_name(name)) continue;
        /* Missing/malformed data on the leaf device is unknown, even if an
         * upstream hub advertises a higher rate. This also handles hot-unplug. */
        if(!is_usb_device_directory(path)) return 0;
        char file_path[USB_SPEED_PATH_MAX + 16], text[64];
        snprintf(file_path, sizeof(file_path), "%s/speed", path);
        FILE * file = fopen(file_path, "r");
        if(!file) return 0;
        uint32_t speed = 0;
        if(fgets(text, sizeof(text), file) && fgetc(file) == EOF && !ferror(file))
            speed = parse_speed(text);
        fclose(file);
        return speed;
    }
    return 0;
}

void usb_link_format(uint32_t kbps, char * text, size_t size)
{
    const char * mode = NULL;
    switch(kbps) {
        case 0: snprintf(text, size, "USB link speed unavailable"); return;
        case 1500: snprintf(text, size, "USB Low-Speed / 1.5 Mbps"); return;
        case 12000: mode = "Full-Speed"; break;
        case 480000: mode = "2.0 High-Speed"; break;
        case 5000000: mode = "SuperSpeed"; break;
        case 10000000:
        case 20000000: mode = "SuperSpeedPlus"; break;
        default: mode = "link"; break;
    }
    if(kbps % 1000) snprintf(text, size, "USB %s / %.3f Mbps", mode, (double)kbps / 1000);
    else snprintf(text, size, "USB %s / %lu Mbps", mode, (unsigned long)(kbps / 1000));
}
