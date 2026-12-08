#include "system_status.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define STATUS_PATH_SIZE 512

static int read_line(const char * path, char * value, size_t value_size)
{
    FILE * file = fopen(path, "r");
    if(file == NULL) return -1;

    char * result = fgets(value, (int)value_size, file);
    fclose(file);
    if(result == NULL) return -1;

    size_t length = strlen(value);
    while(length > 0 && isspace((unsigned char)value[length - 1])) {
        value[--length] = 0;
    }
    return 0;
}

static int read_integer(const char * path, int * value)
{
    char text[32];
    if(read_line(path, text, sizeof(text)) != 0) return -1;

    char * end = NULL;
    long parsed = strtol(text, &end, 10);
    if(end == text) return -1;
    *value = (int)parsed;
    return 0;
}

static int clamp_percent(int value)
{
    if(value < 0) return 0;
    if(value > 100) return 100;
    return value;
}

static int wifi_link_quality(const char * interface_name)
{
    FILE * file = fopen("/proc/net/wireless", "r");
    if(file == NULL) return -1;

    char line[256];
    int quality = -1;
    while(fgets(line, sizeof(line), file) != NULL) {
        char * colon = strchr(line, ':');
        if(colon == NULL) continue;

        *colon = 0;
        char * name = line;
        while(isspace((unsigned char)*name)) name++;
        char * name_end = colon;
        while(name_end > name && isspace((unsigned char)name_end[-1])) {
            *--name_end = 0;
        }
        if(strcmp(name, interface_name) != 0) continue;

        double link = 0.0;
        if(sscanf(colon + 1, " %*x %lf", &link) == 1) {
            quality = clamp_percent((int)((link * 100.0 / 70.0) + 0.5));
        }
        break;
    }

    fclose(file);
    return quality;
}

void system_status_read_wifi(const char * interface_name, wifi_status_t * status)
{
    memset(status, 0, sizeof(*status));
    status->quality_percent = -1;
    if(interface_name == NULL || interface_name[0] == 0) return;

    char path[STATUS_PATH_SIZE];
    snprintf(path, sizeof(path), "/sys/class/net/%s", interface_name);
    if(access(path, F_OK) != 0) return;
    status->present = true;

    char carrier_path[STATUS_PATH_SIZE];
    snprintf(carrier_path, sizeof(carrier_path), "%s/carrier", path);
    int carrier = 0;
    if(read_integer(carrier_path, &carrier) == 0) {
        status->connected = carrier == 1;
    }
    else {
        char operstate_path[STATUS_PATH_SIZE];
        char operstate[32];
        snprintf(operstate_path, sizeof(operstate_path), "%s/operstate", path);
        status->connected = read_line(operstate_path, operstate, sizeof(operstate)) == 0 &&
                            strcmp(operstate, "up") == 0;
    }

    if(status->connected) status->quality_percent = wifi_link_quality(interface_name);
}

static int discover_battery(char * path, size_t path_size)
{
    DIR * directory = opendir("/sys/class/power_supply");
    if(directory == NULL) return -1;

    struct dirent * entry;
    int found = -1;
    while((entry = readdir(directory)) != NULL) {
        if(entry->d_name[0] == '.') continue;

        char candidate[STATUS_PATH_SIZE];
        char type_path[STATUS_PATH_SIZE];
        char type[32];
        snprintf(candidate, sizeof(candidate), "/sys/class/power_supply/%s", entry->d_name);
        snprintf(type_path, sizeof(type_path), "%s/type", candidate);
        if(read_line(type_path, type, sizeof(type)) == 0 && strcasecmp(type, "Battery") == 0) {
            snprintf(path, path_size, "%s", candidate);
            found = 0;
            break;
        }
    }

    closedir(directory);
    return found;
}

void system_status_read_battery(const char * battery_name, battery_status_t * status)
{
    static char discovered_path[STATUS_PATH_SIZE];
    memset(status, 0, sizeof(*status));

    char path[STATUS_PATH_SIZE];
    if(battery_name != NULL && battery_name[0] != 0) {
        snprintf(path, sizeof(path), "/sys/class/power_supply/%s", battery_name);
    }
    else {
        if(discovered_path[0] == 0 &&
           discover_battery(discovered_path, sizeof(discovered_path)) != 0) {
            return;
        }
        snprintf(path, sizeof(path), "%s", discovered_path);
    }

    char capacity_path[STATUS_PATH_SIZE];
    snprintf(capacity_path, sizeof(capacity_path), "%s/capacity", path);
    if(read_integer(capacity_path, &status->capacity_percent) != 0) {
        if(battery_name == NULL || battery_name[0] == 0) discovered_path[0] = 0;
        return;
    }

    status->present = true;
    status->capacity_percent = clamp_percent(status->capacity_percent);

    char state_path[STATUS_PATH_SIZE];
    char state[32];
    snprintf(state_path, sizeof(state_path), "%s/status", path);
    if(read_line(state_path, state, sizeof(state)) == 0) {
        status->charging = strcasecmp(state, "Charging") == 0;
    }
}
