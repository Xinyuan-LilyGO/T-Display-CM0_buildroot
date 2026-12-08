#include "system_info.h"

#include <stdbool.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

static void trim_value(char * text)
{
    size_t length = strlen(text);
    while(length > 0 && (text[length - 1] == '\n' || text[length - 1] == '\r' ||
                         text[length - 1] == ' '))
        text[--length] = '\0';

    if(length >= 2 && text[0] == '"' && text[length - 1] == '"') {
        memmove(text, text + 1, length - 2);
        text[length - 2] = '\0';
    }
}

static bool read_first_line(const char * path, char * destination, size_t size)
{
    FILE * file = fopen(path, "r");
    if(file == NULL) return false;
    bool success = fgets(destination, (int)size, file) != NULL;
    fclose(file);
    if(success) trim_value(destination);
    return success;
}

static void read_os_release(settings_system_info_t * info)
{
    FILE * file = fopen("/etc/os-release", "r");
    if(file == NULL) return;

    char line[256];
    while(fgets(line, sizeof(line), file) != NULL) {
        char * separator = strchr(line, '=');
        if(separator == NULL) continue;
        *separator = '\0';
        char * value = separator + 1;
        trim_value(value);

        if(strcmp(line, "NAME") == 0)
            snprintf(info->os_name, sizeof(info->os_name), "%s", value);
        else if(strcmp(line, "VERSION") == 0 ||
                (strcmp(line, "VERSION_ID") == 0 && info->os_version[0] == '\0'))
            snprintf(info->os_version, sizeof(info->os_version), "%s", value);
    }
    fclose(file);
}

void settings_system_info_refresh_network(settings_system_info_t * info)
{
    info->wired_interface[0] = '\0';
    snprintf(info->wired_mac, sizeof(info->wired_mac), "Not detected");
    DIR * directory = opendir("/sys/class/net");

    struct dirent * entry;
    while(directory != NULL && (entry = readdir(directory)) != NULL) {
        const char * name = entry->d_name;
        char path[512];
        char interface_type[16];

        if(name[0] == '.' || strcmp(name, "lo") == 0) continue;
        if(strlen(name) >= sizeof(info->wired_interface)) continue;

        snprintf(path, sizeof(path), "/sys/class/net/%s/wireless", name);
        if(access(path, F_OK) == 0) continue;
        snprintf(path, sizeof(path), "/sys/class/net/%s/phy80211", name);
        if(access(path, F_OK) == 0) continue;

        /* Physical Ethernet only; neither link-up nor an IP address is required. */
        snprintf(path, sizeof(path), "/sys/class/net/%s/device", name);
        if(access(path, F_OK) != 0) continue;

        snprintf(path, sizeof(path), "/sys/class/net/%s/type", name);
        if(!read_first_line(path, interface_type, sizeof(interface_type)) ||
           strcmp(interface_type, "1") != 0)
            continue;

        snprintf(path, sizeof(path), "/sys/class/net/%s/address", name);
        char address[32];
        if(read_first_line(path, address, sizeof(address)) &&
           strlen(address) == 17 &&
           strcmp(address, "00:00:00:00:00:00") != 0) {
            /* Keep the same selection regardless of directory enumeration order. */
            if(info->wired_interface[0] && strcmp(name, info->wired_interface) >= 0)
                continue;
            snprintf(info->wired_interface, sizeof(info->wired_interface), "%s", name);
            snprintf(info->wired_mac, sizeof(info->wired_mac), "%s", address);
        }
    }
    if(directory != NULL) closedir(directory);
    if(!info->wired_interface[0])
        snprintf(info->wired_interface, sizeof(info->wired_interface), "Not detected");
}

void settings_system_info_read(settings_system_info_t * info)
{
    memset(info, 0, sizeof(*info));
    snprintf(info->model, sizeof(info->model), "Linux device");
    snprintf(info->os_name, sizeof(info->os_name), "Linux");
    snprintf(info->os_version, sizeof(info->os_version), "Unknown");
    snprintf(info->kernel, sizeof(info->kernel), "Unknown");
    snprintf(info->hostname, sizeof(info->hostname), "Unknown");
    snprintf(info->architecture, sizeof(info->architecture), "Unknown");

    if(!read_first_line("/proc/device-tree/model", info->model, sizeof(info->model))) {
        FILE * cpuinfo = fopen("/proc/cpuinfo", "r");
        if(cpuinfo != NULL) {
            char line[256];
            while(fgets(line, sizeof(line), cpuinfo) != NULL) {
                if(strncmp(line, "Model", 5) != 0 && strncmp(line, "Hardware", 8) != 0)
                    continue;
                char * separator = strchr(line, ':');
                if(separator != NULL) {
                    separator++;
                    while(*separator == ' ' || *separator == '\t') separator++;
                    snprintf(info->model, sizeof(info->model), "%s", separator);
                    trim_value(info->model);
                }
                break;
            }
            fclose(cpuinfo);
        }
    }

    read_os_release(info);
    settings_system_info_refresh_network(info);
    gethostname(info->hostname, sizeof(info->hostname) - 1);

    struct utsname details;
    if(uname(&details) == 0) {
        snprintf(info->kernel, sizeof(info->kernel), "%s", details.release);
        snprintf(info->architecture, sizeof(info->architecture), "%s", details.machine);
    }
}
