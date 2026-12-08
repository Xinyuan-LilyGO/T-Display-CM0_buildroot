#ifndef LVGL_STATUS_BAR_SYSTEM_STATUS_H
#define LVGL_STATUS_BAR_SYSTEM_STATUS_H

#include <stdbool.h>

typedef struct {
    bool present;
    bool connected;
    int quality_percent;
} wifi_status_t;

typedef struct {
    bool present;
    bool charging;
    int capacity_percent;
} battery_status_t;

void system_status_read_wifi(const char * interface_name, wifi_status_t * status);
void system_status_read_battery(const char * battery_name, battery_status_t * status);

#endif

