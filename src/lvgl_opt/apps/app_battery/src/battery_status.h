#ifndef BATTERY_STATUS_H
#define BATTERY_STATUS_H

#include <stdbool.h>

typedef struct {
    bool bq25896_present;
    double bq25896_vbus_v;
    double bq25896_vsys_v;
    double bq25896_vbat_v;
    double bq25896_charge_current_a;
    double bq25896_precharge_current_a;
    double bq25896_fast_charge_current_a;
    double bq25896_termination_current_a;
    double bq25896_charge_voltage_limit_v;
    char bq25896_status[32];

    bool bq27220_present;
    int bq27220_full_capacity_mah;
    int bq27220_design_capacity_mah;
    double bq27220_voltage_v;
    double bq27220_current_a;
    double bq27220_temperature_c;
    int bq27220_remaining_capacity_mah;
    int bq27220_soc_percent;
    char bq27220_health[32];
    char bq27220_status[32];
} battery_status_t;

int battery_status_read(battery_status_t * status);

#endif /* BATTERY_STATUS_H */
