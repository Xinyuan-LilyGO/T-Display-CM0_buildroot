#include "status_bar_ui.h"

#include "system_status.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include <lvgl/lvgl.h>

#define STATUS_BAR_SAFE_INSET 40
#define STATUS_BAR_ITEM_GAP 10

typedef struct {
    lv_obj_t * time_label;
    lv_obj_t * wifi_label;
    lv_obj_t * battery_label;
    char wifi_interface[32];
    char battery_name[64];
} status_bar_ui_t;

static status_bar_ui_t ui;

static const char * battery_symbol(int capacity)
{
    if(capacity >= 85) return LV_SYMBOL_BATTERY_FULL;
    if(capacity >= 60) return LV_SYMBOL_BATTERY_3;
    if(capacity >= 35) return LV_SYMBOL_BATTERY_2;
    if(capacity >= 10) return LV_SYMBOL_BATTERY_1;
    return LV_SYMBOL_BATTERY_EMPTY;
}

static void update_status(lv_timer_t * timer)
{
    (void)timer;

    time_t now = time(NULL);
    struct tm local_time;
    char time_text[16] = "--:--";
    if(localtime_r(&now, &local_time) != NULL) {
        strftime(time_text, sizeof(time_text), "%H:%M", &local_time);
    }
    lv_label_set_text(ui.time_label, time_text);

    wifi_status_t wifi;
    system_status_read_wifi(ui.wifi_interface, &wifi);
    char wifi_text[32];
    snprintf(wifi_text, sizeof(wifi_text), "%s", LV_SYMBOL_WIFI);
    lv_label_set_text(ui.wifi_label, wifi_text);
    lv_obj_set_style_text_color(ui.wifi_label,
                                wifi.connected ? lv_color_white() : lv_color_hex(0x737B87), 0);

    battery_status_t battery;
    system_status_read_battery(ui.battery_name, &battery);
    char battery_text[48];
    if(battery.present) {
        snprintf(battery_text, sizeof(battery_text), "%d%% %s%s",
                 battery.capacity_percent,
                 battery.charging ? LV_SYMBOL_CHARGE " " : "",
                 battery_symbol(battery.capacity_percent));
    }
    else {
        snprintf(battery_text, sizeof(battery_text), "--%% %s", LV_SYMBOL_BATTERY_EMPTY);
    }
    lv_label_set_text(ui.battery_label, battery_text);

    lv_color_t battery_color = lv_color_white();
    if(battery.charging) battery_color = lv_color_hex(0x45D483);
    else if(battery.present && battery.capacity_percent <= 15) battery_color = lv_color_hex(0xFF5A64);
    else if(!battery.present) battery_color = lv_color_hex(0x737B87);
    lv_obj_set_style_text_color(ui.battery_label, battery_color, 0);
}

void status_bar_ui_create(const char * wifi_interface, const char * battery_name)
{
    memset(&ui, 0, sizeof(ui));
    snprintf(ui.wifi_interface, sizeof(ui.wifi_interface), "%s",
             wifi_interface != NULL && wifi_interface[0] != 0 ? wifi_interface : "wlan0");
    if(battery_name != NULL) {
        snprintf(ui.battery_name, sizeof(ui.battery_name), "%s", battery_name);
    }

    lv_obj_t * screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x090B0F), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(screen, 0, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_scrollable(screen, false);

    ui.time_label = lv_label_create(screen);
    lv_obj_set_style_text_font(ui.time_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(ui.time_label, lv_color_white(), 0);
    lv_obj_align(ui.time_label, LV_ALIGN_LEFT_MID, STATUS_BAR_SAFE_INSET, 0);

    lv_obj_t * right_status = lv_obj_create(screen);
    lv_obj_set_size(right_status, 210, LV_PCT(100));
    lv_obj_align(right_status, LV_ALIGN_RIGHT_MID, -STATUS_BAR_SAFE_INSET, 0);
    lv_obj_set_style_bg_opa(right_status, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(right_status, 0, 0);
    lv_obj_set_style_pad_all(right_status, 0, 0);
    lv_obj_set_style_pad_column(right_status, STATUS_BAR_ITEM_GAP, 0);
    lv_obj_set_flex_flow(right_status, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right_status, LV_FLEX_ALIGN_END,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(right_status, false);
    lv_obj_set_clickable(right_status, false);

    ui.wifi_label = lv_label_create(right_status);
    lv_obj_set_style_text_font(ui.wifi_label, &lv_font_montserrat_14, 0);

    ui.battery_label = lv_label_create(right_status);
    lv_obj_set_style_text_font(ui.battery_label, &lv_font_montserrat_14, 0);

    lv_obj_t * divider = lv_obj_create(screen);
    lv_obj_set_size(divider, LV_PCT(100), 1);
    lv_obj_align(divider, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(divider, lv_color_hex(0x242832), 0);
    lv_obj_set_style_bg_opa(divider, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(divider, 0, 0);
    lv_obj_set_style_pad_all(divider, 0, 0);
    lv_obj_set_clickable(divider, false);

    update_status(NULL);
    lv_timer_create(update_status, 1000, NULL);
}
