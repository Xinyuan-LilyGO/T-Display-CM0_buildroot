#include "battery_status.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PATH_BUFFER_SIZE 384
#define BQ25896_PATH "/sys/class/power_supply/bq25890-charger-0"
#define BQ27220_PATH "/sys/class/power_supply/bq27220-0"

static int read_line(const char * directory, const char * property,
                     char * value, size_t value_size)
{
    char path[PATH_BUFFER_SIZE];
    FILE * file;
    size_t length;

    snprintf(path, sizeof(path), "%s/%s", directory, property);
    file = fopen(path, "r");
    if(file == NULL) return -1;

    if(fgets(value, (int)value_size, file) == NULL) {
        fclose(file);
        return -1;
    }
    fclose(file);

    length = strlen(value);
    while(length > 0 && isspace((unsigned char)value[length - 1])) {
        value[--length] = 0;
    }
    return 0;
}

static int read_number(const char * directory, const char * property,
                       long long * value)
{
    char text[64];
    char * end;

    if(read_line(directory, property, text, sizeof(text)) != 0) return -1;
    *value = strtoll(text, &end, 10);
    return end == text ? -1 : 0;
}

static int read_optional_number(const char * directory,
                                const char * primary_property,
                                const char * fallback_property,
                                long long * value)
{
    if(read_number(directory, primary_property, value) == 0) return 0;
    if(fallback_property == NULL) return -1;
    return read_number(directory, fallback_property, value);
}

static void read_bq25896(battery_status_t * status)
{
    long long raw;

    status->bq25896_present = access(BQ25896_PATH, R_OK) == 0;
    if(!status->bq25896_present) return;

    if(read_optional_number(BQ25896_PATH, "input_voltage_now",
                            "vbus_voltage_now", &raw) == 0)
        status->bq25896_vbus_v = (double)raw / 1000000.0;
    if(read_optional_number(BQ25896_PATH, "system_voltage_now",
                            "vsys_voltage_now", &raw) == 0)
        status->bq25896_vsys_v = (double)raw / 1000000.0;
    if(read_number(BQ25896_PATH, "voltage_now", &raw) == 0)
        status->bq25896_vbat_v = (double)raw / 1000000.0;
    if(read_number(BQ25896_PATH, "current_now", &raw) == 0)
        status->bq25896_charge_current_a = (double)raw / 1000000.0;
    if(read_number(BQ25896_PATH, "precharge_current", &raw) == 0)
        status->bq25896_precharge_current_a = (double)raw / 1000000.0;
    if(read_number(BQ25896_PATH, "constant_charge_current_max", &raw) == 0)
        status->bq25896_fast_charge_current_a = (double)raw / 1000000.0;
    if(read_number(BQ25896_PATH, "charge_term_current", &raw) == 0)
        status->bq25896_termination_current_a = (double)raw / 1000000.0;
    if(read_number(BQ25896_PATH, "constant_charge_voltage_max", &raw) == 0)
        status->bq25896_charge_voltage_limit_v = (double)raw / 1000000.0;
    if(read_line(BQ25896_PATH, "status", status->bq25896_status,
                 sizeof(status->bq25896_status)) != 0)
        snprintf(status->bq25896_status, sizeof(status->bq25896_status), "--");
}

static void read_bq27220(battery_status_t * status)
{
    long long raw;

    status->bq27220_present = access(BQ27220_PATH, R_OK) == 0;
    if(!status->bq27220_present) return;

    if(read_number(BQ27220_PATH, "charge_full", &raw) == 0)
        status->bq27220_full_capacity_mah = (int)(raw / 1000);
    if(read_number(BQ27220_PATH, "charge_full_design", &raw) == 0)
        status->bq27220_design_capacity_mah = (int)(raw / 1000);
    if(read_number(BQ27220_PATH, "voltage_now", &raw) == 0)
        status->bq27220_voltage_v = (double)raw / 1000000.0;
    if(read_number(BQ27220_PATH, "current_now", &raw) == 0)
        status->bq27220_current_a = (double)raw / 1000000.0;
    if(read_number(BQ27220_PATH, "temp", &raw) == 0)
        status->bq27220_temperature_c = (double)raw / 10.0;
    if(read_number(BQ27220_PATH, "charge_now", &raw) == 0)
        status->bq27220_remaining_capacity_mah = (int)(raw / 1000);
    if(read_number(BQ27220_PATH, "capacity", &raw) == 0)
        status->bq27220_soc_percent = (int)raw;
    if(read_line(BQ27220_PATH, "health", status->bq27220_health,
                 sizeof(status->bq27220_health)) != 0)
        snprintf(status->bq27220_health, sizeof(status->bq27220_health), "--");
    if(read_line(BQ27220_PATH, "status", status->bq27220_status,
                 sizeof(status->bq27220_status)) != 0)
        snprintf(status->bq27220_status, sizeof(status->bq27220_status), "--");
}

int battery_status_read(battery_status_t * status)
{
    if(status == NULL) return -1;
    memset(status, 0, sizeof(*status));

    status->bq25896_vbus_v = NAN;
    status->bq25896_vsys_v = NAN;
    status->bq25896_vbat_v = NAN;
    status->bq25896_charge_current_a = NAN;
    status->bq25896_precharge_current_a = NAN;
    status->bq25896_fast_charge_current_a = NAN;
    status->bq25896_termination_current_a = NAN;
    status->bq25896_charge_voltage_limit_v = NAN;

    status->bq27220_full_capacity_mah = -1;
    status->bq27220_design_capacity_mah = -1;
    status->bq27220_voltage_v = NAN;
    status->bq27220_current_a = NAN;
    status->bq27220_temperature_c = NAN;
    status->bq27220_remaining_capacity_mah = -1;
    status->bq27220_soc_percent = -1;

    snprintf(status->bq25896_status, sizeof(status->bq25896_status), "--");
    snprintf(status->bq27220_health, sizeof(status->bq27220_health), "--");
    snprintf(status->bq27220_status, sizeof(status->bq27220_status), "--");

    read_bq25896(status);
    read_bq27220(status);
    return status->bq25896_present || status->bq27220_present ? 0 : -1;
}
