#include "app_ui.h"
#include "settings_backend.h"
#include "system_info.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <lvgl/lvgl.h>

#define COLOR_BACKGROUND  0xF2F4F3
#define COLOR_SURFACE     0xFFFFFF
#define COLOR_TEXT        0x18201D
#define COLOR_MUTED       0x69736F
#define COLOR_LINE        0xE1E6E3
#define COLOR_ACCENT      0x16825D
#define COLOR_ACCENT_DARK 0x0F6648
#define COLOR_GREEN_SOFT  0xE2F3EC
#define COLOR_BLUE        0x3278C8
#define COLOR_BLUE_SOFT   0xE4EFFB
#define COLOR_CORAL       0xD66555
#define COLOR_CORAL_SOFT  0xF9EAE7
#define COLOR_AMBER       0xB87813
#define COLOR_AMBER_SOFT  0xF7EEDB
#define COLOR_PURPLE      0x7660A8
#define COLOR_PURPLE_SOFT 0xEEE9F7
#define COLOR_ERROR       0xB7433C
#define COLOR_ERROR_SOFT  0xF8E8E6
#define STATUS_NOTICE_MS 3000
#define BACKLIGHT_PATH "/sys/class/backlight/rm69a10-backlight/brightness"
#define BACKLIGHT_MAX_PATH "/sys/class/backlight/rm69a10-backlight/max_brightness"

typedef enum {
    PAGE_MAIN = 0,
    PAGE_WIFI,
    PAGE_BLUETOOTH,
    PAGE_ABOUT
} settings_page_t;

static lv_obj_t * screen;
static lv_obj_t * bluetooth_list_container;
static lv_obj_t * status_banner;
static lv_timer_t * ui_timer;
static settings_backend_t backend;
static settings_system_info_t system_info;

static settings_page_t current_page;
static bool render_requested;
static bool operation_busy;
static settings_task_t active_task;
static bool scan_stop_requested;
static settings_task_t pending_task;
static bool pending_power;
static bool pending_previous_power;
static bool state_known;
static bool wifi_on;
static bool bluetooth_on;
static bool bluetooth_previous_power;
static bool shutdown_requested;
static bool last_landscape;
static char status_message[256];
static bool status_is_error;
static bool status_auto_hide;
static uint32_t status_shown_at;

static settings_wifi_network_t wifi_networks[SETTINGS_MAX_WIFI_NETWORKS];
static int wifi_count;
static settings_bt_device_t bluetooth_devices[SETTINGS_MAX_BT_DEVICES];
static int bluetooth_count;

static lv_obj_t * password_overlay;
static lv_obj_t * password_dialog;
static lv_obj_t * password_field;
static lv_obj_t * password_error;
static char selected_ssid[96];
static settings_wifi_security_t selected_security;

static lv_font_t settings_font_14;
static lv_font_t settings_font_20;
static bool fonts_initialized;
static lv_obj_t * brightness_value_label;

static void radio_switch_changed(lv_event_t * event);

static void request_render(void)
{
    if(operation_busy || status_is_error || status_message[0] == '\0')
        status_auto_hide = false;
    render_requested = true;
}

static void start_status_notice(void)
{
    status_auto_hide = !operation_busy && !status_is_error && status_message[0] != '\0';
    status_shown_at = lv_tick_get();
}

static void init_fonts(void)
{
    if(fonts_initialized) return;
    settings_font_14 = lv_font_montserrat_14;
    settings_font_20 = lv_font_montserrat_20;
    fonts_initialized = true;
}

static bool read_backlight_value(const char * path, int * value)
{
    FILE * file = fopen(path, "r");
    if(file == NULL || fscanf(file, "%d", value) != 1) {
        if(file != NULL) fclose(file);
        return false;
    }
    fclose(file);
    return true;
}

static bool write_backlight_value(int value)
{
    /* Some backlight drivers briefly reject consecutive writes while the
     * panel is updating. Retry the complete sysfs transaction a few times. */
    for(int attempt = 0; attempt < 3; attempt++) {
        FILE * file = fopen(BACKLIGHT_PATH, "w");
        if(file == NULL) continue;

        bool success = fprintf(file, "%d\n", value) > 0 && fflush(file) == 0;
        /* A sysfs close can report an error after the kernel has accepted the
         * value. The flush result is the meaningful write status here. */
        fclose(file);
        if(success) return true;
    }
    return false;
}

static void brightness_changed(lv_event_t * event)
{
    lv_obj_t * slider = lv_event_get_target_obj(event);
    int value = lv_slider_get_value(slider);
    if(!write_backlight_value(value)) {
        status_is_error = true;
        snprintf(status_message, sizeof(status_message), "Unable to set screen brightness");
        request_render();
        return;
    }
    if(brightness_value_label != NULL)
        lv_label_set_text_fmt(brightness_value_label, "%d", value);
}

static void set_plain(lv_obj_t * object)
{
    lv_obj_set_style_bg_opa(object, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_set_style_radius(object, 0, 0);
    lv_obj_set_style_pad_all(object, 0, 0);
    lv_obj_set_style_shadow_width(object, 0, 0);
    lv_obj_set_scrollable(object, false);
}

static lv_obj_t * create_icon(lv_obj_t * parent, const char * symbol,
                              uint32_t foreground, uint32_t background)
{
    lv_obj_t * tile = lv_obj_create(parent);
    lv_obj_set_size(tile, 42, 42);
    lv_obj_set_style_radius(tile, 8, 0);
    lv_obj_set_style_bg_color(tile, lv_color_hex(background), 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tile, 0, 0);
    lv_obj_set_style_pad_all(tile, 0, 0);
    lv_obj_set_scrollable(tile, false);
    lv_obj_set_clickable(tile, false);

    lv_obj_t * icon = lv_label_create(tile);
    lv_label_set_text(icon, symbol);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(icon, lv_color_hex(foreground), 0);
    lv_obj_center(icon);
    return tile;
}

static lv_obj_t * create_switch(lv_obj_t * parent, bool checked,
                                lv_event_cb_t callback, void * user_data)
{
    lv_obj_t * toggle = lv_switch_create(parent);
    lv_obj_set_size(toggle, 54, 30);
    if(checked) lv_obj_add_state(toggle, LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(toggle, lv_color_hex(0xC8CFCC), LV_PART_MAIN);
    lv_obj_set_style_bg_color(toggle, lv_color_hex(COLOR_ACCENT),
                              LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(toggle, lv_color_white(), LV_PART_KNOB);
    bool radio_control = callback == radio_switch_changed;
    bool can_interrupt_scan = active_task == SETTINGS_TASK_BT_SCAN &&
                              pending_task != SETTINGS_TASK_WIFI_POWER &&
                              pending_task != SETTINGS_TASK_BT_POWER;
    if(shutdown_requested || (radio_control && operation_busy && !can_interrupt_scan))
        lv_obj_add_state(toggle, LV_STATE_DISABLED);
    lv_obj_add_event_cb(toggle, callback, LV_EVENT_VALUE_CHANGED, user_data);
    return toggle;
}

static lv_obj_t * create_group(lv_obj_t * parent, const char * heading)
{
    lv_obj_t * block = lv_obj_create(parent);
    set_plain(block);
    lv_obj_set_width(block, lv_pct(100));
    lv_obj_set_height(block, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(block, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(block, last_landscape ? 6 : 8, 0);

    lv_obj_t * title = lv_label_create(block);
    lv_label_set_text(title, heading);
    lv_obj_set_style_text_color(title, lv_color_hex(COLOR_MUTED), 0);
    lv_obj_set_style_text_font(title, &settings_font_14, 0);
    lv_obj_set_style_pad_left(title, 4, 0);

    lv_obj_t * group = lv_obj_create(block);
    lv_obj_set_width(group, lv_pct(100));
    lv_obj_set_height(group, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(group, 8, 0);
    lv_obj_set_style_bg_color(group, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(group, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(group, 1, 0);
    lv_obj_set_style_border_color(group, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_shadow_width(group, 0, 0);
    lv_obj_set_style_pad_all(group, 0, 0);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(group, false);
    return group;
}

static void create_separator(lv_obj_t * parent)
{
    lv_obj_t * line = lv_obj_create(parent);
    lv_obj_set_size(line, lv_pct(100), 1);
    lv_obj_set_style_bg_color(line, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(line, 0, 0);
    lv_obj_set_style_pad_all(line, 0, 0);
    lv_obj_set_style_radius(line, 0, 0);
    lv_obj_set_scrollable(line, false);
}

static lv_obj_t * create_row_base(lv_obj_t * parent, int height)
{
    lv_obj_t * row = lv_obj_create(parent);
    lv_obj_set_size(row, lv_pct(100), height);
    lv_obj_set_style_radius(row, 0, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(0xEEF2F0), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_hor(row, 16, 0);
    lv_obj_set_style_pad_ver(row, 10, 0);
    lv_obj_set_style_pad_column(row, 13, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(row, false);
    return row;
}

static lv_obj_t * create_row_text(lv_obj_t * row, const char * title,
                                  const char * subtitle)
{
    lv_obj_t * text = lv_obj_create(row);
    set_plain(text);
    lv_obj_set_clickable(text, false);
    lv_obj_set_height(text, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(text, 1);
    lv_obj_set_flex_flow(text, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(text, 3, 0);

    lv_obj_t * title_label = lv_label_create(text);
    lv_label_set_text(title_label, title);
    lv_obj_set_width(title_label, lv_pct(100));
    lv_label_set_long_mode(title_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(title_label, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_text_font(title_label, &settings_font_14, 0);

    if(subtitle != NULL && subtitle[0] != '\0') {
        lv_obj_t * subtitle_label = lv_label_create(text);
        lv_label_set_text(subtitle_label, subtitle);
        lv_obj_set_width(subtitle_label, lv_pct(100));
        lv_label_set_long_mode(subtitle_label, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(subtitle_label, lv_color_hex(COLOR_MUTED), 0);
        lv_obj_set_style_text_font(subtitle_label, &settings_font_14, 0);
    }
    return text;
}

static lv_obj_t * create_navigation_row(lv_obj_t * parent, const char * symbol,
                                        uint32_t foreground, uint32_t background,
                                        const char * title, const char * subtitle,
                                        lv_event_cb_t callback, void * user_data)
{
    lv_obj_t * row = create_row_base(parent, 76);
    create_icon(row, symbol, foreground, background);
    create_row_text(row, title, subtitle);

    lv_obj_t * arrow = lv_label_create(row);
    lv_label_set_text(arrow, LV_SYMBOL_RIGHT);
    lv_obj_set_style_text_color(arrow, lv_color_hex(0x9AA39F), 0);
    lv_obj_set_style_text_font(arrow, &lv_font_montserrat_14, 0);

    lv_obj_set_clickable(row, true);
    lv_obj_add_event_cb(row, callback, LV_EVENT_CLICKED, user_data);
    return row;
}

static bool submit_operation_with_security(settings_task_t task, bool power,
                                           settings_wifi_security_t wifi_security,
                                           const char * argument,
                                           const char * secret,
                                           const char * message)
{
    if(operation_busy || (shutdown_requested && task != SETTINGS_TASK_SHUTDOWN)) return false;
    if(!settings_backend_submit(&backend, task, power, wifi_security,
                                argument, secret)) {
        snprintf(status_message, sizeof(status_message), "Unable to start system operation");
        status_is_error = true;
        request_render();
        return false;
    }

    operation_busy = true;
    active_task = task;
    scan_stop_requested = false;
    status_is_error = false;
    snprintf(status_message, sizeof(status_message), "%s", message);
    request_render();
    return true;
}

static bool submit_operation(settings_task_t task, bool power,
                             const char * argument, const char * secret,
                             const char * message)
{
    return submit_operation_with_security(task, power,
                                          SETTINGS_WIFI_SECURITY_UNKNOWN,
                                          argument, secret, message);
}

static void rotation_clicked(lv_event_t * event)
{
    static const char * angles[] = { "0", "90" };
    if(operation_busy || shutdown_requested) return;
    uint32_t selected = (uint32_t)(uintptr_t)lv_event_get_user_data(event);
    if(selected >= sizeof(angles) / sizeof(angles[0])) return;

    /* A press dragged into the gap must not rotate the display on release. */
    lv_indev_t * indev = lv_indev_active();
    if(indev != NULL && (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER ||
                        lv_indev_get_type(indev) == LV_INDEV_TYPE_BUTTON)) {
        lv_point_t point;
        lv_area_t area;
        lv_indev_get_point(indev, &point);
        lv_obj_get_coords(lv_event_get_target_obj(event), &area);
        if(point.x < area.x1 || point.x > area.x2 ||
           point.y < area.y1 || point.y > area.y2) return;
    }
    submit_operation(SETTINGS_TASK_SCREEN_ROTATION, false, angles[selected], NULL,
                     "Requesting screen rotation...");
}

static void navigation_clicked(lv_event_t * event)
{
    if(shutdown_requested) return;
    current_page = (settings_page_t)(intptr_t)lv_event_get_user_data(event);
    status_message[0] = '\0';
    status_is_error = false;
    if(operation_busy) {
        if(active_task == SETTINGS_TASK_BT_SCAN && current_page != PAGE_BLUETOOTH) {
            settings_backend_cancel_scan(&backend);
            scan_stop_requested = true;
            if(pending_task == SETTINGS_TASK_NONE || pending_task == SETTINGS_TASK_WIFI_SCAN)
                pending_task = current_page == PAGE_WIFI && wifi_on && wifi_count == 0 ?
                               SETTINGS_TASK_WIFI_SCAN : SETTINGS_TASK_NONE;
        }
        if(active_task == SETTINGS_TASK_BT_SCAN && current_page == PAGE_BLUETOOTH)
            snprintf(status_message, sizeof(status_message), "%s",
                     scan_stop_requested ? "Stopping scan..." : "Scanning for Bluetooth devices...");
        request_render();
        return;
    }

    if(current_page == PAGE_WIFI && wifi_on && wifi_count == 0)
        submit_operation(SETTINGS_TASK_WIFI_SCAN, false, NULL, NULL, "Scanning for Wi-Fi networks...");
    else request_render();
}

static void back_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    if(shutdown_requested) return;
    if(operation_busy && active_task == SETTINGS_TASK_BT_SCAN) {
        settings_backend_cancel_scan(&backend);
        scan_stop_requested = true;
        if(pending_task == SETTINGS_TASK_WIFI_SCAN) pending_task = SETTINGS_TASK_NONE;
    }
    current_page = PAGE_MAIN;
    status_message[0] = '\0';
    request_render();
}

static void radio_switch_changed(lv_event_t * event)
{
    if(shutdown_requested) return;
    lv_obj_t * toggle = lv_event_get_target_obj(event);
    settings_task_t task = (settings_task_t)(intptr_t)lv_event_get_user_data(event);
    bool enabled = lv_obj_has_state(toggle, LV_STATE_CHECKED);
    bool * state = task == SETTINGS_TASK_WIFI_POWER ? &wifi_on : &bluetooth_on;
    bool previous = *state;
    *state = enabled;

    if(operation_busy && active_task == SETTINGS_TASK_BT_SCAN &&
       pending_task != SETTINGS_TASK_WIFI_POWER && pending_task != SETTINGS_TASK_BT_POWER) {
        pending_task = task;
        pending_power = enabled;
        pending_previous_power = previous;
        if(task == SETTINGS_TASK_BT_POWER) bluetooth_previous_power = previous;
        settings_backend_cancel_scan(&backend);
        scan_stop_requested = true;
        status_is_error = false;
        snprintf(status_message, sizeof(status_message), "Stopping scan...");
        request_render();
        return;
    }

    if(!submit_operation(task, enabled, NULL, NULL,
                         enabled ? "Turning on..." : "Turning off...")) {
        *state = previous;
        request_render();
    }
    else if(task == SETTINGS_TASK_BT_POWER) bluetooth_previous_power = previous;
}

static void begin_shutdown(void)
{
    if(!submit_operation(SETTINGS_TASK_SHUTDOWN, false, NULL, NULL, "Shutting down..."))
        shutdown_requested = false;
    request_render();
}

static void shutdown_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    if(shutdown_requested) return;
    shutdown_requested = true;
    /* Shutdown replaces any power change waiting for Bluetooth scan cleanup. */
    if(pending_task == SETTINGS_TASK_WIFI_POWER) wifi_on = pending_previous_power;
    else if(pending_task == SETTINGS_TASK_BT_POWER) bluetooth_on = pending_previous_power;
    pending_task = SETTINGS_TASK_NONE;
    if(operation_busy) {
        if(active_task == SETTINGS_TASK_BT_SCAN) {
            settings_backend_cancel_scan(&backend);
            scan_stop_requested = true;
        }
        status_is_error = false;
        snprintf(status_message, sizeof(status_message), "Waiting for current operation before shutdown...");
        request_render();
        return;
    }
    begin_shutdown();
}

static void scan_clicked(lv_event_t * event)
{
    if(shutdown_requested) return;
    settings_task_t task = (settings_task_t)(intptr_t)lv_event_get_user_data(event);
    if(operation_busy && active_task == SETTINGS_TASK_BT_SCAN &&
       task == SETTINGS_TASK_BT_SCAN) {
        settings_backend_cancel_scan(&backend);
        scan_stop_requested = true;
        snprintf(status_message, sizeof(status_message), "Stopping scan...");
        request_render();
        return;
    }
    submit_operation(task, false, NULL, NULL,
                     task == SETTINGS_TASK_WIFI_SCAN ? "Scanning for Wi-Fi networks..."
                                                     : "Scanning for Bluetooth devices...");
}

static void password_cancelled(lv_event_t * event)
{
    LV_UNUSED(event);
    lv_group_t * group = lv_group_get_default();
    if(group != NULL) lv_group_set_editing(group, false);
    if(password_overlay != NULL) lv_obj_delete_async(password_overlay);
    password_overlay = NULL;
    password_dialog = NULL;
    password_field = NULL;
    password_error = NULL;
}

static void password_ready(lv_event_t * event)
{
    LV_UNUSED(event);
    if(password_field == NULL) return;
    const char * password = lv_textarea_get_text(password_field);
    size_t length = strlen(password);
    bool valid = false;
    const char * error = "Invalid Wi-Fi password";

    if(selected_security == SETTINGS_WIFI_SECURITY_WPA_SAE) {
        valid = length >= 1 && length <= 63;
        error = "WPA3 password must be 1-63 characters";
    }
    else if(selected_security == SETTINGS_WIFI_SECURITY_WEP) {
        bool hex_10_or_26 = length == 10 || length == 26;
        for(size_t i = 0; hex_10_or_26 && i < length; i++) {
            char character = password[i];
            if(!((character >= '0' && character <= '9') ||
                 (character >= 'a' && character <= 'f') ||
                 (character >= 'A' && character <= 'F')))
                hex_10_or_26 = false;
        }
        valid = length == 5 || length == 13 || hex_10_or_26;
        error = "WEP key: 5/13 characters or 10/26 hex digits";
    }
    else {
        bool hex_64 = length == 64;
        for(size_t i = 0; hex_64 && i < length; i++) {
            char character = password[i];
            if(!((character >= '0' && character <= '9') ||
                 (character >= 'a' && character <= 'f') ||
                 (character >= 'A' && character <= 'F')))
                hex_64 = false;
        }
        valid = (length >= 8 && length <= 63) || hex_64;
        error = "WPA password: 8-63 characters or 64 hex digits";
    }
    if(!valid) {
        lv_label_set_text(password_error, error);
        return;
    }

    char password_copy[128];
    snprintf(password_copy, sizeof(password_copy), "%s", password);
    lv_group_t * group = lv_group_get_default();
    if(group != NULL) lv_group_set_editing(group, false);
    if(password_overlay != NULL) lv_obj_delete_async(password_overlay);
    password_overlay = NULL;
    password_dialog = NULL;
    password_field = NULL;
    password_error = NULL;
    submit_operation_with_security(SETTINGS_TASK_WIFI_CONNECT, false,
                                   selected_security, selected_ssid,
                                   password_copy, "Connecting to Wi-Fi...");
}

/* ROTATION_FIX_1：旋转时只调整密码弹窗尺寸，保留输入、光标和键盘状态。 */
static void layout_password_dialog(void)
{
    if(password_dialog == NULL) return;
    int32_t width = lv_obj_get_width(screen);
    int32_t height = lv_obj_get_height(screen);
    lv_obj_set_size(password_dialog, width > 520 ? 500 : width - 28,
                    height > 680 ? 600 : height - 24);
    lv_obj_center(password_dialog);
    lv_obj_move_foreground(password_overlay);
}

static void show_password_dialog(const char * ssid,
                                 settings_wifi_security_t security)
{
    snprintf(selected_ssid, sizeof(selected_ssid), "%s", ssid);
    selected_security = security;

    password_overlay = lv_obj_create(screen);
    lv_obj_set_ignore_layout(password_overlay, true);
    lv_obj_set_size(password_overlay, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(password_overlay, 0, 0);
    lv_obj_set_style_radius(password_overlay, 0, 0);
    lv_obj_set_style_bg_color(password_overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(password_overlay, LV_OPA_50, 0);
    lv_obj_set_style_border_width(password_overlay, 0, 0);
    lv_obj_set_style_pad_all(password_overlay, 0, 0);
    lv_obj_set_scrollable(password_overlay, false);

    lv_obj_t * dialog = lv_obj_create(password_overlay);
    password_dialog = dialog;
    lv_obj_set_style_radius(dialog, 8, 0);
    lv_obj_set_style_bg_color(dialog, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(dialog, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(dialog, 0, 0);
    lv_obj_set_style_pad_all(dialog, 18, 0);
    lv_obj_set_style_pad_row(dialog, 12, 0);
    lv_obj_set_flex_flow(dialog, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(dialog, false);
    layout_password_dialog();

    lv_obj_t * title = lv_label_create(dialog);
    lv_label_set_text_fmt(title, "Connect to %s", ssid);
    lv_obj_set_width(title, lv_pct(100));
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(title, &settings_font_20, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(COLOR_TEXT), 0);

    password_field = lv_textarea_create(dialog);
    lv_obj_set_size(password_field, lv_pct(100), 52);
    lv_textarea_set_one_line(password_field, true);
    lv_textarea_set_password_mode(password_field, true);
    lv_textarea_set_max_length(password_field, 64);
    lv_textarea_set_placeholder_text(password_field, "Enter Wi-Fi password");
    lv_obj_set_style_text_font(password_field, &settings_font_14, 0);
    lv_obj_set_style_border_color(password_field, lv_color_hex(COLOR_ACCENT), LV_STATE_FOCUSED);
    lv_obj_add_event_cb(password_field, password_ready, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(password_field, password_cancelled, LV_EVENT_CANCEL, NULL);

    password_error = lv_label_create(dialog);
    lv_label_set_text(password_error, "");
    lv_obj_set_style_text_color(password_error, lv_color_hex(COLOR_ERROR), 0);
    lv_obj_set_style_text_font(password_error, &settings_font_14, 0);

    lv_obj_t * keyboard = lv_keyboard_create(dialog);
    lv_obj_set_width(keyboard, lv_pct(100));
    lv_obj_set_height(keyboard, 0);
    lv_obj_set_flex_grow(keyboard, 1);
    lv_keyboard_set_textarea(keyboard, password_field);
    lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_TEXT_LOWER);

    lv_group_t * group = lv_group_get_default();
    if(group != NULL) {
        lv_group_focus_obj(password_field);
        lv_group_set_editing(group, true);
    }
    lv_obj_move_foreground(password_overlay);
}

static void wifi_network_clicked(lv_event_t * event)
{
    int index = (int)(intptr_t)lv_event_get_user_data(event);
    if(index < 0 || index >= wifi_count || operation_busy) return;
    settings_wifi_network_t * network = &wifi_networks[index];
    if(network->security == SETTINGS_WIFI_SECURITY_ENTERPRISE ||
       network->security == SETTINGS_WIFI_SECURITY_UNKNOWN) {
        snprintf(status_message, sizeof(status_message), "%s",
                 network->security == SETTINGS_WIFI_SECURITY_ENTERPRISE ?
                 "Enterprise Wi-Fi is not supported" :
                 "This Wi-Fi security type is not supported");
        status_is_error = true;
        request_render();
    }
    else if(network->security == SETTINGS_WIFI_SECURITY_WPA_PSK ||
            network->security == SETTINGS_WIFI_SECURITY_WPA_SAE ||
            network->security == SETTINGS_WIFI_SECURITY_WPA_PSK_SAE ||
            network->security == SETTINGS_WIFI_SECURITY_WEP) {
        show_password_dialog(network->ssid, network->security);
    }
    else if(network->connected) {
        snprintf(status_message, sizeof(status_message), "%s is connected", network->ssid);
        status_is_error = false;
        start_status_notice();
        request_render();
    }
    else submit_operation_with_security(SETTINGS_TASK_WIFI_CONNECT, false,
                                        network->security, network->ssid, NULL,
                                        "Connecting to Wi-Fi...");
}

static void bluetooth_device_clicked(lv_event_t * event)
{
    int index = (int)(intptr_t)lv_event_get_user_data(event);
    if(index < 0 || index >= bluetooth_count || operation_busy) return;
    settings_bt_device_t * device = &bluetooth_devices[index];
    if(device->connected) {
        snprintf(status_message, sizeof(status_message), "%s is connected", device->name);
        status_is_error = false;
        start_status_notice();
        request_render();
        return;
    }
    submit_operation(SETTINGS_TASK_BT_CONNECT, false, device->address, NULL,
                     "Pairing and connecting Bluetooth device...");
}

static lv_obj_t * create_page_shell(const char * title, bool show_back)
{
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);

    lv_obj_t * header = lv_obj_create(screen);
    lv_obj_set_size(header, lv_pct(100), last_landscape ? 60 : 76);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_bg_color(header, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(header, 1, 0);
    lv_obj_set_style_border_side(header, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(header, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_pad_hor(header, 18, 0);
    lv_obj_set_style_pad_ver(header, last_landscape ? 4 : 12, 0);
    lv_obj_set_style_pad_column(header, 12, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(header, false);

    if(show_back) {
        lv_obj_t * back = lv_button_create(header);
        lv_obj_set_size(back, 48, 48);
        lv_obj_set_style_radius(back, 8, 0);
        lv_obj_set_style_bg_color(back, lv_color_hex(COLOR_BACKGROUND), 0);
        lv_obj_set_style_bg_color(back, lv_color_hex(COLOR_LINE), LV_STATE_PRESSED);
        lv_obj_set_style_shadow_width(back, 0, 0);
        lv_obj_set_style_border_width(back, 0, 0);
        lv_obj_add_event_cb(back, back_clicked, LV_EVENT_CLICKED, NULL);
        lv_obj_t * icon = lv_label_create(back);
        lv_label_set_text(icon, LV_SYMBOL_LEFT);
        lv_obj_set_style_text_color(icon, lv_color_hex(COLOR_TEXT), 0);
        lv_obj_center(icon);
    }
    else create_icon(header, LV_SYMBOL_SETTINGS, COLOR_ACCENT, COLOR_GREEN_SOFT);

    lv_obj_t * heading = lv_label_create(header);
    lv_label_set_text(heading, title);
    lv_obj_set_style_text_font(heading, &settings_font_20, 0);
    lv_obj_set_style_text_color(heading, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_flex_grow(heading, 1);

    lv_obj_t * body = lv_obj_create(screen);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_height(body, 0);
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_style_radius(body, 0, 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 0, 0);
    lv_obj_set_style_pad_all(body, last_landscape ? 12 : 18, 0);
    lv_obj_set_style_pad_row(body, last_landscape ? 12 : 18, 0);
    lv_obj_set_style_pad_column(body, last_landscape ? 12 : 18, 0);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
    return body;
}

static void create_status_banner(lv_obj_t * parent)
{
    if(status_message[0] == '\0') return;
    lv_obj_t * banner = lv_obj_create(parent);
    status_banner = banner;
    lv_obj_set_size(banner, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(banner, 8, 0);
    lv_obj_set_style_bg_color(banner,
                              lv_color_hex(status_is_error ? COLOR_ERROR_SOFT : COLOR_GREEN_SOFT), 0);
    lv_obj_set_style_bg_opa(banner, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(banner, 0, 0);
    lv_obj_set_style_pad_all(banner, last_landscape ? 8 : 13, 0);
    lv_obj_set_style_pad_column(banner, 10, 0);
    lv_obj_set_flex_flow(banner, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(banner, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(banner, false);

    lv_obj_t * icon = lv_label_create(banner);
    lv_label_set_text(icon, operation_busy ? LV_SYMBOL_REFRESH :
                      (status_is_error ? LV_SYMBOL_WARNING : LV_SYMBOL_OK));
    lv_obj_set_style_text_color(icon,
                                lv_color_hex(status_is_error ? COLOR_ERROR : COLOR_ACCENT), 0);

    lv_obj_t * label = lv_label_create(banner);
    lv_label_set_text(label, status_message);
    lv_obj_set_flex_grow(label, 1);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(label,
                                lv_color_hex(status_is_error ? COLOR_ERROR : COLOR_ACCENT_DARK), 0);
    lv_obj_set_style_text_font(label, &settings_font_14, 0);
}

static void create_profile_panel(lv_obj_t * parent)
{
    lv_obj_t * panel = lv_obj_create(parent);
    lv_obj_set_width(panel, lv_pct(100));
    lv_obj_set_height(panel, last_landscape ? LV_SIZE_CONTENT : 116);
    lv_obj_set_style_radius(panel, 8, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x173D32), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel, 0, 0);
    lv_obj_set_style_pad_all(panel, last_landscape ? 12 : 18, 0);
    lv_obj_set_style_pad_row(panel, 10, 0);
    lv_obj_set_style_pad_column(panel, last_landscape ? 12 : 14, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(panel, false);

    lv_obj_t * mark = lv_obj_create(panel);
    lv_obj_set_size(mark, last_landscape ? 48 : 62, last_landscape ? 48 : 62);
    lv_obj_set_style_radius(mark, 8, 0);
    lv_obj_set_style_bg_color(mark, lv_color_hex(0xF0C96B), 0);
    lv_obj_set_style_bg_opa(mark, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(mark, 0, 0);
    lv_obj_set_style_pad_all(mark, 0, 0);
    lv_obj_set_scrollable(mark, false);
    lv_obj_t * mark_icon = lv_label_create(mark);
    lv_label_set_text(mark_icon, LV_SYMBOL_HOME);
    lv_obj_set_style_text_font(mark_icon, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(mark_icon, lv_color_hex(0x173D32), 0);
    lv_obj_center(mark_icon);

    lv_obj_t * text = lv_obj_create(panel);
    set_plain(text);
    lv_obj_set_height(text, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(text, 1);
    lv_obj_set_flex_flow(text, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(text, 4, 0);

    lv_obj_t * name = lv_label_create(text);
    lv_label_set_text(name, system_info.hostname);
    lv_obj_set_width(name, lv_pct(100));
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(name, &settings_font_20, 0);
    lv_obj_set_style_text_color(name, lv_color_white(), 0);

    lv_obj_t * model = lv_label_create(text);
    lv_label_set_text(model, system_info.model);
    lv_obj_set_width(model, lv_pct(100));
    lv_label_set_long_mode(model, last_landscape ? LV_LABEL_LONG_MODE_WRAP : LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(model, &settings_font_14, 0);
    lv_obj_set_style_text_color(model, lv_color_hex(0xBBD1CA), 0);

    lv_obj_t * state = lv_label_create(text);
    if(state_known)
        lv_label_set_text_fmt(state, "%s  Wi-Fi   %s  Bluetooth",
                              wifi_on ? "on" : "off", bluetooth_on ? "on" : "off");
    else lv_label_set_text(state, "Reading connection status...");
    lv_obj_set_width(state, lv_pct(100));
    lv_label_set_long_mode(state, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(state, &settings_font_14, 0);
    lv_obj_set_style_text_color(state, lv_color_hex(0xF0C96B), 0);
}

static void create_main_connectivity(lv_obj_t * parent)
{
    lv_obj_t * group = create_group(parent, "Connectivity");

    lv_obj_t * wifi = create_row_base(group, last_landscape ? 64 : 78);
    create_icon(wifi, LV_SYMBOL_WIFI, COLOR_BLUE, COLOR_BLUE_SOFT);
    create_row_text(wifi, "Wi-Fi", state_known ? (wifi_on ? "On" : "Off") : "Reading...");
    create_switch(wifi, wifi_on, radio_switch_changed, (void *)(intptr_t)SETTINGS_TASK_WIFI_POWER);
    lv_obj_set_clickable(wifi, true);
    lv_obj_add_event_cb(wifi, navigation_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)PAGE_WIFI);

    create_separator(group);

    lv_obj_t * bluetooth = create_row_base(group, last_landscape ? 64 : 78);
    create_icon(bluetooth, LV_SYMBOL_BLUETOOTH, COLOR_PURPLE, COLOR_PURPLE_SOFT);
    create_row_text(bluetooth, "Bluetooth", state_known ? (bluetooth_on ? "On" : "Off") : "Reading...");
    create_switch(bluetooth, bluetooth_on, radio_switch_changed,
                  (void *)(intptr_t)SETTINGS_TASK_BT_POWER);
    lv_obj_set_clickable(bluetooth, true);
    lv_obj_add_event_cb(bluetooth, navigation_clicked, LV_EVENT_CLICKED,
                        (void *)(intptr_t)PAGE_BLUETOOTH);
}

static void create_about_row(lv_obj_t * group)
{
    lv_obj_t * row = create_navigation_row(group, LV_SYMBOL_LIST, COLOR_AMBER, COLOR_AMBER_SOFT,
                                           "About", system_info.os_name, navigation_clicked,
                                           (void *)(intptr_t)PAGE_ABOUT);
    if(last_landscape) lv_obj_set_height(row, 64);
}

static void create_brightness_row(lv_obj_t * group)
{
    int maximum = 100;
    int current = 0;
    bool available = read_backlight_value(BACKLIGHT_MAX_PATH, &maximum) &&
                     read_backlight_value(BACKLIGHT_PATH, &current) && maximum > 0;
    if(maximum <= 0) maximum = 100;
    if(current < 0) current = 0;
    if(current > maximum) current = maximum;

    lv_obj_t * row = create_row_base(group, last_landscape ? 64 : 74);
    lv_obj_set_clickable(row, false);
    create_icon(row, LV_SYMBOL_EYE_OPEN, COLOR_AMBER, COLOR_AMBER_SOFT);
    create_row_text(row, "Screen brightness", available ? "Drag to adjust" : "Unavailable");

    lv_obj_t * slider = lv_slider_create(row);
    lv_obj_set_width(slider, last_landscape ? 200 : 170);
    lv_slider_set_range(slider, 0, maximum);
    lv_slider_set_value(slider, current, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(slider, lv_color_hex(COLOR_LINE), LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_hex(COLOR_AMBER), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, lv_color_hex(COLOR_AMBER), LV_PART_KNOB);
    /* Keep a generous vertical hit target for touch input. */
    lv_obj_set_height(slider, 28);
    lv_obj_set_style_width(slider, 34, LV_PART_KNOB);
    if(!available || shutdown_requested) lv_obj_add_state(slider, LV_STATE_DISABLED);
    lv_obj_add_event_cb(slider, brightness_changed, LV_EVENT_VALUE_CHANGED, NULL);

    brightness_value_label = lv_label_create(row);
    lv_obj_set_width(brightness_value_label, 32);
    lv_obj_set_style_text_align(brightness_value_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(brightness_value_label, lv_color_hex(COLOR_MUTED), 0);
    lv_label_set_text(brightness_value_label, available ? "0" : "--");
    if(available) lv_label_set_text_fmt(brightness_value_label, "%d", current);
}

static void create_rotation_row(lv_obj_t * group)
{
    static const char * const labels[] = { "portrait", "landscape" };
    lv_obj_t * row = create_row_base(group, last_landscape ? 72 : 82);
    lv_obj_set_clickable(row, false);
    create_icon(row, LV_SYMBOL_REFRESH, COLOR_BLUE, COLOR_BLUE_SOFT);
    create_row_text(row, "Screen rotation", "Choose an angle");

    lv_obj_t * controls = lv_obj_create(row);
    set_plain(controls);
    lv_obj_set_clickable(controls, false);
    lv_obj_set_size(controls, 252, 48);
    lv_obj_set_flex_flow(controls, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(controls, 20, 0);

    /* Independent buttons leave the entire gap outside their hit areas. */
    for(uint32_t i = 0; i < sizeof(labels) / sizeof(labels[0]); i++) {
        lv_obj_t * button = lv_button_create(controls);
        lv_obj_set_size(button, 116, 48);
        lv_obj_set_ext_click_area(button, 0);
        lv_obj_set_style_pad_all(button, 0, 0);
        lv_obj_set_style_radius(button, 6, 0);
        lv_obj_set_style_border_width(button, 0, 0);
        lv_obj_set_style_shadow_width(button, 0, 0);
        lv_obj_set_style_text_font(button, &settings_font_14, 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(COLOR_BLUE_SOFT), 0);
        lv_obj_set_style_text_color(button, lv_color_hex(COLOR_BLUE), 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(COLOR_BLUE), LV_STATE_PRESSED);
        lv_obj_set_style_text_color(button, lv_color_white(), LV_STATE_PRESSED);
        if(operation_busy || shutdown_requested) lv_obj_add_state(button, LV_STATE_DISABLED);
        lv_obj_add_event_cb(button, rotation_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)i);

        lv_obj_t * label = lv_label_create(button);
        lv_label_set_text(label, labels[i]);
        lv_obj_set_clickable(label, false);
        lv_obj_center(label);
    }
}

static void create_main_system(lv_obj_t * parent)
{
    lv_obj_t * group = create_group(parent, "System");
    create_brightness_row(group);
    create_separator(group);
    create_rotation_row(group);
    create_separator(group);
    create_about_row(group);
    create_separator(group);

    lv_obj_t * shutdown = create_row_base(group, last_landscape ? 64 : 74);
    lv_obj_set_clickable(shutdown, false);
    create_icon(shutdown, LV_SYMBOL_POWER, COLOR_ERROR, COLOR_ERROR_SOFT);
    create_row_text(shutdown, "Shut down", "Power off this device");
    lv_obj_t * power_button = lv_button_create(shutdown);
    lv_obj_set_size(power_button, 104, 42);
    lv_obj_set_style_bg_color(power_button, lv_color_hex(COLOR_ERROR), 0);
    lv_obj_set_style_shadow_width(power_button, 0, 0);
    lv_obj_t * power_label = lv_label_create(power_button);
    lv_label_set_text(power_label, "Power off");
    lv_obj_set_style_text_color(power_label, lv_color_white(), 0);
    lv_obj_center(power_label);
    lv_obj_add_event_cb(power_button, shutdown_clicked, LV_EVENT_CLICKED, NULL);
    if(shutdown_requested) {
        lv_obj_add_state(shutdown, LV_STATE_DISABLED);
        lv_obj_add_state(power_button, LV_STATE_DISABLED);
    }
}

static void render_main(void)
{
    lv_obj_t * body = create_page_shell("Settings", false);

    if(last_landscape) {
        lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);
        lv_obj_set_scrollable(body, false);

        lv_obj_t * left = lv_obj_create(body);
        set_plain(left);
        lv_obj_set_width(left, lv_pct(34));
        lv_obj_set_height(left, lv_pct(100));
        lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(left, 12, 0);
        lv_obj_set_scrollable(left, true);
        lv_obj_set_scroll_dir(left, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(left, LV_SCROLLBAR_MODE_AUTO);
        create_profile_panel(left);

        lv_obj_t * right = lv_obj_create(body);
        set_plain(right);
        lv_obj_set_height(right, lv_pct(100));
        lv_obj_set_flex_grow(right, 1);
        lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(right, 12, 0);
        lv_obj_set_scrollable(right, true);
        lv_obj_set_scroll_dir(right, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(right, LV_SCROLLBAR_MODE_AUTO);
        create_status_banner(right);
        create_main_connectivity(right);
        create_main_system(right);
    }
    else {
        lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
        create_status_banner(body);
        create_profile_panel(body);
        create_main_connectivity(body);
        create_main_system(body);
    }
}

static lv_obj_t * create_master_panel(lv_obj_t * parent, const char * symbol,
                                      uint32_t foreground, uint32_t background,
                                      const char * title, const char * subtitle,
                                      bool enabled, settings_task_t power_task,
                                      settings_task_t scan_task)
{
    lv_obj_t * panel = lv_obj_create(parent);
    lv_obj_set_width(panel, lv_pct(100));
    lv_obj_set_height(panel, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(panel, 8, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_pad_all(panel, 16, 0);
    lv_obj_set_style_pad_row(panel, 14, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(panel, false);

    lv_obj_t * top = lv_obj_create(panel);
    set_plain(top);
    lv_obj_set_size(top, lv_pct(100), 50);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top, 12, 0);
    create_icon(top, symbol, foreground, background);
    create_row_text(top, title, subtitle);
    create_switch(top, enabled, radio_switch_changed, (void *)(intptr_t)power_task);

    lv_obj_t * scan = lv_button_create(panel);
    lv_obj_set_size(scan, lv_pct(100), 48);
    lv_obj_set_style_radius(scan, 8, 0);
    lv_obj_set_style_bg_color(scan, lv_color_hex(enabled ? COLOR_ACCENT : 0xCFD5D2), 0);
    lv_obj_set_style_bg_color(scan, lv_color_hex(COLOR_ACCENT_DARK), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(scan, 0, 0);
    lv_obj_set_style_border_width(scan, 0, 0);
    bool can_stop = operation_busy && active_task == SETTINGS_TASK_BT_SCAN &&
                    scan_task == SETTINGS_TASK_BT_SCAN;
    if((!enabled || operation_busy) && !can_stop)
        lv_obj_add_state(scan, LV_STATE_DISABLED);
    if(can_stop && scan_stop_requested) lv_obj_add_state(scan, LV_STATE_DISABLED);
    lv_obj_add_event_cb(scan, scan_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)scan_task);
    lv_obj_t * label = lv_label_create(scan);
    lv_label_set_text(label, can_stop ?
                      (scan_stop_requested ? "Stopping..." : LV_SYMBOL_STOP "  Stop scan") :
                      operation_busy ? LV_SYMBOL_REFRESH "  Working..." :
                      LV_SYMBOL_REFRESH "  Scan again");
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_set_style_text_font(label, &settings_font_14, 0);
    lv_obj_center(label);
    return panel;
}

static void create_empty_state(lv_obj_t * parent, const char * symbol,
                               const char * title, const char * detail)
{
    lv_obj_t * empty = lv_obj_create(parent);
    lv_obj_set_size(empty, lv_pct(100), 170);
    lv_obj_set_style_radius(empty, 8, 0);
    lv_obj_set_style_bg_color(empty, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(empty, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(empty, 1, 0);
    lv_obj_set_style_border_color(empty, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_pad_all(empty, 18, 0);
    lv_obj_set_style_pad_row(empty, 7, 0);
    lv_obj_set_flex_flow(empty, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(empty, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(empty, false);
    lv_obj_t * icon = lv_label_create(empty);
    lv_label_set_text(icon, symbol);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(icon, lv_color_hex(COLOR_MUTED), 0);
    lv_obj_t * heading = lv_label_create(empty);
    lv_label_set_text(heading, title);
    lv_obj_set_style_text_font(heading, &settings_font_14, 0);
    lv_obj_set_style_text_color(heading, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_t * text = lv_label_create(empty);
    lv_label_set_text(text, detail);
    lv_obj_set_width(text, lv_pct(100));
    lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(text, &settings_font_14, 0);
    lv_obj_set_style_text_color(text, lv_color_hex(COLOR_MUTED), 0);
}

static const char * wifi_security_description(settings_wifi_security_t security)
{
    switch(security) {
        case SETTINGS_WIFI_SECURITY_OPEN: return "Open network";
        case SETTINGS_WIFI_SECURITY_WPA_PSK: return "WPA password required";
        case SETTINGS_WIFI_SECURITY_WPA_SAE: return "WPA3 password required";
        case SETTINGS_WIFI_SECURITY_WPA_PSK_SAE:
            return "WPA2/WPA3 password required";
        case SETTINGS_WIFI_SECURITY_WEP: return "WEP key required";
        case SETTINGS_WIFI_SECURITY_OWE: return "Enhanced Open";
        case SETTINGS_WIFI_SECURITY_ENTERPRISE: return "Enterprise Wi-Fi";
        default: return "Unsupported security";
    }
}

static bool wifi_security_uses_lock(settings_wifi_security_t security)
{
    return security != SETTINGS_WIFI_SECURITY_OPEN &&
           security != SETTINGS_WIFI_SECURITY_OWE;
}

static void create_wifi_list(lv_obj_t * parent)
{
    if(!wifi_on) {
        create_empty_state(parent, LV_SYMBOL_WIFI, "Wi-Fi is off", "Turn it on to scan nearby networks");
        return;
    }
    if(wifi_count == 0) {
        create_empty_state(parent, LV_SYMBOL_REFRESH,
                           operation_busy ? "Scanning" : "No networks found",
                           operation_busy ? "Nearby networks will appear when scanning completes" : "Tap Scan again to find networks");
        return;
    }

    lv_obj_t * group = create_group(parent, "Available networks");
    for(int i = 0; i < wifi_count; i++) {
        if(i > 0) create_separator(group);
        settings_wifi_network_t * network = &wifi_networks[i];
        char detail[96];
        if(network->connected)
            snprintf(detail, sizeof(detail), "Connected - %s - Signal %d%%",
                     wifi_security_description(network->security), network->signal);
        else
            snprintf(detail, sizeof(detail), "%s - Signal %d%%",
                     wifi_security_description(network->security), network->signal);

        lv_obj_t * row = create_row_base(group, 72);
        create_icon(row, LV_SYMBOL_WIFI,
                    network->connected ? COLOR_ACCENT : COLOR_BLUE,
                    network->connected ? COLOR_GREEN_SOFT : COLOR_BLUE_SOFT);
        create_row_text(row, network->ssid, detail);
        lv_obj_t * state = lv_label_create(row);
        lv_label_set_text(state, network->connected ? LV_SYMBOL_OK :
                          (wifi_security_uses_lock(network->security) ?
                           LV_SYMBOL_EYE_CLOSE : LV_SYMBOL_RIGHT));
        lv_obj_set_style_text_color(state,
                                    lv_color_hex(network->connected ? COLOR_ACCENT : COLOR_MUTED), 0);
        lv_obj_set_clickable(row, true);
        if(operation_busy) lv_obj_add_state(row, LV_STATE_DISABLED);
        lv_obj_add_event_cb(row, wifi_network_clicked, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
    }
}

static void create_bluetooth_list(lv_obj_t * parent)
{
    if(!bluetooth_on) {
        create_empty_state(parent, LV_SYMBOL_BLUETOOTH, "Bluetooth is off", "Turn it on to scan nearby devices");
        return;
    }
    if(bluetooth_count == 0) {
        create_empty_state(parent, LV_SYMBOL_REFRESH,
                           operation_busy ? "Scanning" : "No devices found",
                           operation_busy ? "Scanning usually takes a few seconds" : "Make sure the device is discoverable");
        return;
    }

    lv_obj_t * group = create_group(parent, "Nearby devices");
    for(int i = 0; i < bluetooth_count; i++) {
        if(i > 0) create_separator(group);
        settings_bt_device_t * device = &bluetooth_devices[i];
        lv_obj_t * row = create_row_base(group, 74);
        create_icon(row, LV_SYMBOL_BLUETOOTH,
                    device->connected ? COLOR_ACCENT : COLOR_PURPLE,
                    device->connected ? COLOR_GREEN_SOFT : COLOR_PURPLE_SOFT);
        create_row_text(row, device->name,
                        device->connected ? "Connected" : device->address);
        lv_obj_t * state = lv_label_create(row);
        lv_label_set_text(state, device->connected ? LV_SYMBOL_OK : LV_SYMBOL_RIGHT);
        lv_obj_set_style_text_color(state,
                                    lv_color_hex(device->connected ? COLOR_ACCENT : COLOR_MUTED), 0);
        lv_obj_set_clickable(row, true);
        if(operation_busy) lv_obj_add_state(row, LV_STATE_DISABLED);
        lv_obj_add_event_cb(row, bluetooth_device_clicked, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
    }
}

static void mount_bluetooth_list(lv_obj_t * parent)
{
    bluetooth_list_container = lv_obj_create(parent);
    set_plain(bluetooth_list_container);
    lv_obj_set_size(bluetooth_list_container, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bluetooth_list_container, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(bluetooth_list_container, false);
    create_bluetooth_list(bluetooth_list_container);
}

static void render_radio_detail(bool wifi)
{
    lv_obj_t * body = create_page_shell(wifi ? "Wi-Fi" : "Bluetooth", true);

    if(last_landscape) {
        lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);
        lv_obj_set_scrollable(body, false);

        lv_obj_t * left = lv_obj_create(body);
        set_plain(left);
        lv_obj_set_width(left, lv_pct(36));
        lv_obj_set_height(left, lv_pct(100));
        lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(left, 16, 0);
        create_master_panel(left,
                            wifi ? LV_SYMBOL_WIFI : LV_SYMBOL_BLUETOOTH,
                            wifi ? COLOR_BLUE : COLOR_PURPLE,
                            wifi ? COLOR_BLUE_SOFT : COLOR_PURPLE_SOFT,
                            wifi ? "Wi-Fi" : "Bluetooth",
                            wifi ? (wifi_on ? "Ready to discover nearby networks" : "Currently off")
                                 : (bluetooth_on ? "Ready to connect accessories" : "Currently off"),
                            wifi ? wifi_on : bluetooth_on,
                            wifi ? SETTINGS_TASK_WIFI_POWER : SETTINGS_TASK_BT_POWER,
                            wifi ? SETTINGS_TASK_WIFI_SCAN : SETTINGS_TASK_BT_SCAN);

        lv_obj_t * right = lv_obj_create(body);
        set_plain(right);
        lv_obj_set_height(right, lv_pct(100));
        lv_obj_set_flex_grow(right, 1);
        lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(right, 16, 0);
        lv_obj_set_scroll_dir(right, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(right, LV_SCROLLBAR_MODE_AUTO);
        create_status_banner(right);
        if(wifi) create_wifi_list(right);
        else mount_bluetooth_list(right);
    }
    else {
        lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
        create_status_banner(body);
        create_master_panel(body,
                            wifi ? LV_SYMBOL_WIFI : LV_SYMBOL_BLUETOOTH,
                            wifi ? COLOR_BLUE : COLOR_PURPLE,
                            wifi ? COLOR_BLUE_SOFT : COLOR_PURPLE_SOFT,
                            wifi ? "Wi-Fi" : "Bluetooth",
                            wifi ? (wifi_on ? "Ready to discover nearby networks" : "Currently off")
                                 : (bluetooth_on ? "Ready to connect accessories" : "Currently off"),
                            wifi ? wifi_on : bluetooth_on,
                            wifi ? SETTINGS_TASK_WIFI_POWER : SETTINGS_TASK_BT_POWER,
                            wifi ? SETTINGS_TASK_WIFI_SCAN : SETTINGS_TASK_BT_SCAN);
        if(wifi) create_wifi_list(body);
        else mount_bluetooth_list(body);
    }
}

static void create_info_row(lv_obj_t * group, const char * label, const char * value)
{
    lv_obj_t * row = create_row_base(group, 82);
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(row, 82, 0);
    lv_obj_t * name = lv_label_create(row);
    lv_label_set_text(name, label);
    lv_obj_set_width(name, lv_pct(34));
    lv_obj_set_style_text_font(name, &settings_font_14, 0);
    lv_obj_set_style_text_color(name, lv_color_hex(COLOR_MUTED), 0);
    lv_obj_t * detail = lv_label_create(row);
    lv_label_set_text(detail, value);
    lv_obj_set_flex_grow(detail, 1);
    lv_label_set_long_mode(detail, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(detail, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_font(detail, &settings_font_14, 0);
    lv_obj_set_style_text_color(detail, lv_color_hex(COLOR_TEXT), 0);
}

static void render_about(void)
{
    settings_system_info_refresh_network(&system_info);
    lv_obj_t * body = create_page_shell("About", true);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);

    lv_obj_t * identity = lv_obj_create(body);
    lv_obj_set_size(identity, lv_pct(100), 156);
    lv_obj_set_style_radius(identity, 8, 0);
    lv_obj_set_style_bg_color(identity, lv_color_hex(0x173D32), 0);
    lv_obj_set_style_bg_opa(identity, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(identity, 0, 0);
    lv_obj_set_style_pad_all(identity, 18, 0);
    lv_obj_set_style_pad_row(identity, 7, 0);
    lv_obj_set_flex_flow(identity, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(identity, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(identity, false);
    lv_obj_t * icon = lv_label_create(identity);
    lv_label_set_text(icon, LV_SYMBOL_SETTINGS);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(icon, lv_color_hex(0xF0C96B), 0);
    lv_obj_t * host = lv_label_create(identity);
    lv_label_set_text(host, system_info.hostname);
    lv_obj_set_style_text_font(host, &settings_font_20, 0);
    lv_obj_set_style_text_color(host, lv_color_white(), 0);
    lv_obj_t * model = lv_label_create(identity);
    lv_label_set_text(model, system_info.model);
    lv_obj_set_width(model, lv_pct(100));
    lv_label_set_long_mode(model, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(model, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(model, &settings_font_14, 0);
    lv_obj_set_style_text_color(model, lv_color_hex(0xBBD1CA), 0);

    lv_obj_t * device = create_group(body, "Device information");
    create_info_row(device, "Model", system_info.model);
    create_separator(device);
    create_info_row(device, "Device name", system_info.hostname);
    create_separator(device);
    create_info_row(device, "Architecture", system_info.architecture);
    create_separator(device);
    create_info_row(device, "Ethernet interface", system_info.wired_interface);
    create_separator(device);
    create_info_row(device, "Ethernet MAC address", system_info.wired_mac);

    lv_obj_t * software = create_group(body, "Software information");
    create_info_row(software, "System", system_info.os_name);
    create_separator(software);
    create_info_row(software, "OS version", system_info.os_version);
    create_separator(software);
    create_info_row(software, "Kernel version", system_info.kernel);
    create_separator(software);
    char lvgl_version[32];
    snprintf(lvgl_version, sizeof(lvgl_version), "%d.%d.%d",
             LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
    create_info_row(software, "LVGL version", lvgl_version);
    create_separator(software);
    create_info_row(software, "Settings app", "1.0.29");
}

static void render_current_page(void)
{
    int32_t width = lv_obj_get_width(screen);
    int32_t height = lv_obj_get_height(screen);
    if(width <= 0 || height <= 0) return;

    render_requested = false;
    bluetooth_list_container = NULL;
    status_banner = NULL;
    brightness_value_label = NULL;
    last_landscape = width > height;

    /* ROTATION_FIX_2：重建页面时保留 Wi-Fi 密码弹窗，避免旋转或后台刷新丢失输入。 */
    if(password_overlay != NULL && current_page == PAGE_WIFI) {
        for(int32_t i = (int32_t)lv_obj_get_child_count(screen) - 1; i >= 0; i--) {
            lv_obj_t * child = lv_obj_get_child(screen, i);
            if(child != password_overlay) lv_obj_delete(child);
        }
    }
    else {
        password_overlay = NULL;
        password_dialog = NULL;
        password_field = NULL;
        password_error = NULL;
        lv_obj_clean(screen);
    }
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_text_font(screen, &settings_font_14, 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_scrollable(screen, false);

    if(current_page == PAGE_WIFI) render_radio_detail(true);
    else if(current_page == PAGE_BLUETOOTH) render_radio_detail(false);
    else if(current_page == PAGE_ABOUT) render_about();
    else render_main();
    layout_password_dialog();
}

/* ROTATION_FIX_3：屏幕尺寸事件直接更新当前页，后台操作继续沿用原有状态。 */
static void screen_size_changed(lv_event_t * event)
{
    if(lv_event_get_target_obj(event) != screen) return;
    render_current_page();
}

static void copy_wifi_result(const settings_backend_result_t * result)
{
    wifi_count = result->wifi_count;
    if(wifi_count > SETTINGS_MAX_WIFI_NETWORKS) wifi_count = SETTINGS_MAX_WIFI_NETWORKS;
    memcpy(wifi_networks, result->wifi, (size_t)wifi_count * sizeof(wifi_networks[0]));
}

static void copy_bluetooth_result(const settings_backend_result_t * result)
{
    bluetooth_count = result->bluetooth_count;
    if(bluetooth_count > SETTINGS_MAX_BT_DEVICES) bluetooth_count = SETTINGS_MAX_BT_DEVICES;
    memcpy(bluetooth_devices, result->bluetooth,
           (size_t)bluetooth_count * sizeof(bluetooth_devices[0]));
}

static void handle_backend_result(const settings_backend_result_t * result)
{
    if(result->partial) {
        if(active_task == SETTINGS_TASK_BT_SCAN && !scan_stop_requested && !shutdown_requested &&
           current_page == PAGE_BLUETOOTH) {
            copy_bluetooth_result(result);
            /* Keep power/stop/back objects alive while a touch is in progress. */
            if(bluetooth_list_container != NULL && !render_requested) {
                lv_obj_clean(bluetooth_list_container);
                create_bluetooth_list(bluetooth_list_container);
            }
        }
        return;
    }
    operation_busy = false;
    active_task = SETTINGS_TASK_NONE;
    scan_stop_requested = false;
    if(result->task == SETTINGS_TASK_SHUTDOWN) {
        shutdown_requested = result->success;
        operation_busy = result->success;
        active_task = result->success ? SETTINGS_TASK_SHUTDOWN : SETTINGS_TASK_NONE;
        status_auto_hide = false;
        status_is_error = !result->success;
        snprintf(status_message, sizeof(status_message), "%s", result->message);
        request_render();
        return;
    }
    if(shutdown_requested) {
        /* Keep radio state accurate if the subsequent shutdown request fails. */
        if(result->task == SETTINGS_TASK_INITIALIZE) {
            wifi_on = result->wifi_on;
            bluetooth_on = result->bluetooth_on;
            state_known = true;
        }
        else if(result->task == SETTINGS_TASK_WIFI_POWER || result->task == SETTINGS_TASK_WIFI_SCAN ||
                result->task == SETTINGS_TASK_WIFI_CONNECT) wifi_on = result->wifi_on;
        else if(result->bluetooth_state_known) bluetooth_on = result->bluetooth_on;
        else if(result->task == SETTINGS_TASK_BT_POWER) bluetooth_on = bluetooth_previous_power;
        else if(result->task == SETTINGS_TASK_BT_CONNECT && result->success) bluetooth_on = true;
        if(result->task == SETTINGS_TASK_WIFI_SCAN && result->success) copy_wifi_result(result);
        if(result->task == SETTINGS_TASK_BT_SCAN) copy_bluetooth_result(result);
        if(!wifi_on) wifi_count = 0;
        if(!bluetooth_on) bluetooth_count = 0;
        begin_shutdown();
        return;
    }
    /* Wait for scan cleanup before using the single backend worker again. */
    if(result->task == SETTINGS_TASK_BT_SCAN && pending_task != SETTINGS_TASK_NONE) {
        settings_task_t next_task = pending_task;
        pending_task = SETTINGS_TASK_NONE;
        const char * message = next_task == SETTINGS_TASK_WIFI_SCAN ?
                               "Scanning for Wi-Fi networks..." :
                               pending_power ? "Turning on..." : "Turning off...";
        if(!submit_operation(next_task, pending_power, NULL, NULL, message)) {
            if(next_task == SETTINGS_TASK_WIFI_POWER) wifi_on = pending_previous_power;
            else if(next_task == SETTINGS_TASK_BT_POWER) bluetooth_on = pending_previous_power;
            request_render();
        }
        return;
    }
    status_is_error = !result->success && !result->cancelled;
    snprintf(status_message, sizeof(status_message), "%s", result->message);
    start_status_notice();
    if(result->cancelled || result->timed_out) {
        if(result->task == SETTINGS_TASK_BT_SCAN) copy_bluetooth_result(result);
        if(result->task == SETTINGS_TASK_BT_POWER) {
            bluetooth_on = result->bluetooth_state_known ? result->bluetooth_on : bluetooth_previous_power;
            if(!bluetooth_on) bluetooth_count = 0;
        }
        request_render();
        return;
    }

    if(result->task == SETTINGS_TASK_INITIALIZE) {
        wifi_on = result->wifi_on;
        bluetooth_on = result->bluetooth_on;
        state_known = true;
        if(result->success) status_message[0] = '\0';
    }
    else if(result->task == SETTINGS_TASK_WIFI_POWER) {
        wifi_on = result->wifi_on;
        if(!wifi_on) wifi_count = 0;
        if(result->success && wifi_on) {
            submit_operation(SETTINGS_TASK_WIFI_SCAN, false, NULL, NULL, "Scanning for Wi-Fi networks...");
            return;
        }
    }
    else if(result->task == SETTINGS_TASK_WIFI_SCAN) {
        wifi_on = result->wifi_on;
        if(result->success) copy_wifi_result(result);
    }
    else if(result->task == SETTINGS_TASK_WIFI_CONNECT) {
        wifi_on = true;
        if(result->success) {
            submit_operation(SETTINGS_TASK_WIFI_SCAN, false, NULL, NULL, "Connected. Refreshing...");
            return;
        }
    }
    else if(result->task == SETTINGS_TASK_BT_POWER) {
        bluetooth_on = result->bluetooth_state_known ? result->bluetooth_on : bluetooth_previous_power;
        if(!bluetooth_on) bluetooth_count = 0;
    }
    else if(result->task == SETTINGS_TASK_BT_SCAN) {
        if(result->bluetooth_state_known) bluetooth_on = result->bluetooth_on;
        copy_bluetooth_result(result);
    }
    else if(result->task == SETTINGS_TASK_BT_CONNECT) {
        bluetooth_on = true;
        if(result->success && current_page == PAGE_BLUETOOTH) {
            submit_operation(SETTINGS_TASK_BT_SCAN, false, NULL, NULL, "Connected. Refreshing...");
            return;
        }
    }
    request_render();
}

static void ui_timer_callback(lv_timer_t * timer)
{
    LV_UNUSED(timer);
    settings_backend_result_t result;
    if(settings_backend_poll(&backend, &result)) handle_backend_result(&result);

    if(status_auto_hide && !operation_busy && !status_is_error &&
       lv_tick_elaps(status_shown_at) >= STATUS_NOTICE_MS) {
        status_auto_hide = false;
        status_message[0] = '\0';
        /* Reclaim the banner space without rebuilding controls or a password dialog. */
        if(status_banner != NULL) {
            lv_obj_delete(status_banner);
            status_banner = NULL;
        }
    }

    if(render_requested) render_current_page();
}

void app_ui_create(void)
{
    init_fonts();
    settings_backend_init(&backend);
    settings_system_info_read(&system_info);

    screen = lv_screen_active();
    current_page = PAGE_MAIN;
    operation_busy = true;
    state_known = false;
    status_is_error = false;
    snprintf(status_message, sizeof(status_message), "Reading device status...");

    if(!settings_backend_submit(&backend, SETTINGS_TASK_INITIALIZE, false,
                                SETTINGS_WIFI_SECURITY_UNKNOWN, NULL, NULL)) {
        operation_busy = false;
        state_known = true;
        status_is_error = true;
        snprintf(status_message, sizeof(status_message),
                 "Unable to start device status check");
    }
    render_current_page();
    lv_obj_add_event_cb(screen, screen_size_changed, LV_EVENT_SIZE_CHANGED, NULL);
    /* ROTATION_FIX_4：保留 120 ms 后台结果与提示消息处理，移除窗口宽高轮询。 */
    ui_timer = lv_timer_create(ui_timer_callback, 120, NULL);
}
