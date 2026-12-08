#include "app_ui.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lvgl/lvgl.h>

#include "cellular_backend.h"

#define COLOR_BACKGROUND  0xF3F5F4
#define COLOR_SURFACE     0xFFFFFF
#define COLOR_TEXT        0x18201D
#define COLOR_MUTED       0x69736F
#define COLOR_BORDER      0xDCE2DF
#define COLOR_ACCENT      0x117A55
#define COLOR_ACCENT_DARK 0x0B5D41
#define COLOR_ACCENT_SOFT 0xE2F2EB
#define COLOR_AMBER       0xB86B0B
#define COLOR_AMBER_SOFT  0xFFF0D8
#define COLOR_RED         0xB8423A
#define COLOR_RED_SOFT    0xFCE8E6
#define COLOR_BLUE        0x236E8A
#define COLOR_BLUE_SOFT   0xE6F1F5

#define UI_POLL_PERIOD_MS 100

static cellular_backend_t backend;
static cellular_info_t current_info;
static bool backend_initialized;
static bool reading;
static bool render_requested;
static lv_obj_t * screen;
static lv_timer_t * ui_timer;

static void set_plain(lv_obj_t * object)
{
    lv_obj_set_style_bg_opa(object, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_set_style_pad_all(object, 0, 0);
    lv_obj_set_style_radius(object, 0, 0);
    lv_obj_set_scrollable(object, false);
}

static void set_initial_info(void)
{
    const char * device = getenv("CELLULAR_UART_DEVICE");
    memset(&current_info, 0, sizeof(current_info));
    current_info.state = CELLULAR_STATE_READING;
    current_info.signal_percent = -1;
    current_info.signal_dbm = -999;
    snprintf(current_info.device, sizeof(current_info.device), "%s",
             device && device[0] ? device : "/dev/ttyACM0");
    snprintf(current_info.iccid, sizeof(current_info.iccid), "--");
    snprintf(current_info.imsi, sizeof(current_info.imsi), "--");
    snprintf(current_info.imei, sizeof(current_info.imei), "--");
    snprintf(current_info.firmware, sizeof(current_info.firmware), "--");
    snprintf(current_info.operator_name, sizeof(current_info.operator_name), "--");
    snprintf(current_info.registration, sizeof(current_info.registration), "Reading modem");
    snprintf(current_info.message, sizeof(current_info.message), "Reading SIM card data");
}

static void state_appearance(const char ** label, uint32_t * color,
                             uint32_t * soft_color)
{
    if(reading || current_info.state == CELLULAR_STATE_READING) {
        *label = "Reading";
        *color = COLOR_BLUE;
        *soft_color = COLOR_BLUE_SOFT;
    }
    else if(current_info.state == CELLULAR_STATE_READY) {
        *label = "Ready";
        *color = COLOR_ACCENT;
        *soft_color = COLOR_ACCENT_SOFT;
    }
    else if(current_info.state == CELLULAR_STATE_NO_SIM) {
        *label = "No SIM";
        *color = COLOR_AMBER;
        *soft_color = COLOR_AMBER_SOFT;
    }
    else if(current_info.state == CELLULAR_STATE_SIM_LOCKED) {
        *label = "SIM locked";
        *color = COLOR_AMBER;
        *soft_color = COLOR_AMBER_SOFT;
    }
    else {
        *label = current_info.state == CELLULAR_STATE_NO_MODEM ? "No modem" : "Error";
        *color = COLOR_RED;
        *soft_color = COLOR_RED_SOFT;
    }
}

static lv_obj_t * create_panel(lv_obj_t * parent)
{
    lv_obj_t * panel = lv_obj_create(parent);
    lv_obj_set_width(panel, lv_pct(100));
    lv_obj_set_style_radius(panel, 8, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_shadow_width(panel, 0, 0);
    lv_obj_set_style_pad_all(panel, 18, 0);
    lv_obj_set_scrollable(panel, false);
    return panel;
}

static lv_obj_t * create_section_title(lv_obj_t * parent, const char * text)
{
    lv_obj_t * label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_hex(COLOR_MUTED), 0);
    return label;
}

static void refresh_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    if(reading || !backend_initialized) return;
    if(cellular_backend_request(&backend)) {
        reading = true;
        current_info.state = CELLULAR_STATE_READING;
        snprintf(current_info.message, sizeof(current_info.message), "Reading SIM card data");
        render_requested = true;
    }
}

static lv_obj_t * create_header(lv_obj_t * parent, bool wide)
{
    const char * state_label;
    uint32_t state_color;
    uint32_t state_soft;
    lv_obj_t * header = lv_obj_create(parent);
    lv_obj_t * identity;
    lv_obj_t * title;
    lv_obj_t * subtitle;
    lv_obj_t * actions;
    lv_obj_t * status;
    lv_obj_t * dot;
    lv_obj_t * label;
    lv_obj_t * refresh;

    state_appearance(&state_label, &state_color, &state_soft);
    lv_obj_set_size(header, lv_pct(100), wide ? 72 : 88);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_bg_color(header, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(header, 1, 0);
    lv_obj_set_style_border_side(header, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(header, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_pad_hor(header, wide ? 22 : 18, 0);
    lv_obj_set_style_pad_ver(header, 12, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(header, false);

    identity = lv_obj_create(header);
    set_plain(identity);
    lv_obj_set_height(identity, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(identity, 1);
    lv_obj_set_flex_flow(identity, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(identity, 2, 0);

    title = lv_label_create(identity);
    lv_label_set_text(title, "Cellular");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(COLOR_TEXT), 0);

    subtitle = lv_label_create(identity);
    lv_label_set_text(subtitle, wide ? "SIM card reader" : current_info.device);
    lv_obj_set_width(subtitle, lv_pct(100));
    lv_label_set_long_mode(subtitle, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(subtitle, lv_color_hex(COLOR_MUTED), 0);

    actions = lv_obj_create(header);
    set_plain(actions);
    lv_obj_set_size(actions, LV_SIZE_CONTENT, 42);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(actions, LV_FLEX_ALIGN_END,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(actions, 8, 0);

    status = lv_obj_create(actions);
    lv_obj_set_size(status, LV_SIZE_CONTENT, 34);
    lv_obj_set_style_min_width(status, wide ? 96 : 84, 0);
    lv_obj_set_style_radius(status, 8, 0);
    lv_obj_set_style_bg_color(status, lv_color_hex(state_soft), 0);
    lv_obj_set_style_bg_opa(status, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(status, 0, 0);
    lv_obj_set_style_pad_hor(status, 10, 0);
    lv_obj_set_style_pad_ver(status, 0, 0);
    lv_obj_set_flex_flow(status, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status, 7, 0);
    lv_obj_set_scrollable(status, false);

    dot = lv_obj_create(status);
    lv_obj_set_size(dot, 8, 8);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(state_color), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(dot, 0, 0);
    lv_obj_set_style_pad_all(dot, 0, 0);

    label = lv_label_create(status);
    lv_label_set_text(label, state_label);
    lv_obj_set_style_text_color(label, lv_color_hex(state_color), 0);

    refresh = lv_button_create(actions);
    lv_obj_set_size(refresh, 42, 42);
    lv_obj_set_style_radius(refresh, 8, 0);
    lv_obj_set_style_bg_color(refresh, lv_color_hex(COLOR_ACCENT), 0);
    lv_obj_set_style_bg_color(refresh, lv_color_hex(COLOR_ACCENT_DARK), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(refresh, 0, 0);
    lv_obj_set_style_border_width(refresh, 0, 0);
    if(reading || !backend_initialized) lv_obj_add_state(refresh, LV_STATE_DISABLED);
    lv_obj_add_event_cb(refresh, refresh_clicked, LV_EVENT_CLICKED, NULL);
    label = lv_label_create(refresh);
    lv_label_set_text(label, LV_SYMBOL_REFRESH);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_center(label);
    return header;
}

static void create_signal_bars(lv_obj_t * parent, int percent)
{
    int index;
    int active = percent < 0 ? 0 : (percent + 19) / 20;
    lv_obj_t * bars = lv_obj_create(parent);
    set_plain(bars);
    lv_obj_set_size(bars, 70, 42);
    lv_obj_set_flex_flow(bars, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bars, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(bars, 5, 0);
    for(index = 0; index < 5; index++) {
        lv_obj_t * bar = lv_obj_create(bars);
        lv_obj_set_size(bar, 8, 10 + index * 6);
        lv_obj_set_style_radius(bar, 2, 0);
        lv_obj_set_style_bg_color(bar,
                                  lv_color_hex(index < active ? COLOR_ACCENT : COLOR_BORDER), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(bar, 0, 0);
        lv_obj_set_style_pad_all(bar, 0, 0);
    }
}

static lv_obj_t * create_overview_panel(lv_obj_t * parent, bool wide)
{
    const char * state_label;
    uint32_t state_color;
    uint32_t state_soft;
    char signal_text[32];
    lv_obj_t * panel = create_panel(parent);
    lv_obj_t * top;
    lv_obj_t * sim_icon;
    lv_obj_t * sim_label;
    lv_obj_t * identity;
    lv_obj_t * operator_label;
    lv_obj_t * registration;
    lv_obj_t * separator;
    lv_obj_t * bottom;
    lv_obj_t * signal_copy;
    lv_obj_t * signal_value;

    state_appearance(&state_label, &state_color, &state_soft);
    lv_obj_set_height(panel, wide ? lv_pct(100) : 238);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 16, 0);

    top = lv_obj_create(panel);
    set_plain(top);
    lv_obj_set_size(top, lv_pct(100), 112);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top, 16, 0);

    sim_icon = lv_obj_create(top);
    lv_obj_set_size(sim_icon, 78, 96);
    lv_obj_set_style_radius(sim_icon, 8, 0);
    lv_obj_set_style_bg_color(sim_icon, lv_color_hex(state_soft), 0);
    lv_obj_set_style_bg_opa(sim_icon, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sim_icon, 2, 0);
    lv_obj_set_style_border_color(sim_icon, lv_color_hex(state_color), 0);
    lv_obj_set_scrollable(sim_icon, false);
    sim_label = lv_label_create(sim_icon);
    lv_label_set_text(sim_label, "SIM");
    lv_obj_set_style_text_font(sim_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(sim_label, lv_color_hex(state_color), 0);
    lv_obj_center(sim_label);

    identity = lv_obj_create(top);
    set_plain(identity);
    lv_obj_set_height(identity, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(identity, 1);
    lv_obj_set_flex_flow(identity, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(identity, 7, 0);

    operator_label = lv_label_create(identity);
    lv_label_set_text(operator_label,
                      current_info.operator_name[0] ? current_info.operator_name : "--");
    lv_obj_set_width(operator_label, lv_pct(100));
    lv_label_set_long_mode(operator_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(operator_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(operator_label, lv_color_hex(COLOR_TEXT), 0);

    registration = lv_label_create(identity);
    lv_label_set_text(registration, current_info.registration);
    lv_obj_set_width(registration, lv_pct(100));
    lv_label_set_long_mode(registration, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(registration, lv_color_hex(state_color), 0);

    separator = lv_obj_create(panel);
    lv_obj_set_size(separator, lv_pct(100), 1);
    lv_obj_set_style_bg_color(separator, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_bg_opa(separator, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(separator, 0, 0);
    lv_obj_set_style_pad_all(separator, 0, 0);

    bottom = lv_obj_create(panel);
    set_plain(bottom);
    lv_obj_set_width(bottom, lv_pct(100));
    lv_obj_set_height(bottom, 58);
    lv_obj_set_flex_flow(bottom, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bottom, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    signal_copy = lv_obj_create(bottom);
    set_plain(signal_copy);
    lv_obj_set_height(signal_copy, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(signal_copy, 1);
    lv_obj_set_flex_flow(signal_copy, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(signal_copy, 3, 0);
    create_section_title(signal_copy, "SIGNAL");
    signal_value = lv_label_create(signal_copy);
    if(current_info.signal_percent >= 0)
        snprintf(signal_text, sizeof(signal_text), "%d%%  %d dBm",
                 current_info.signal_percent, current_info.signal_dbm);
    else
        snprintf(signal_text, sizeof(signal_text), "--");
    lv_label_set_text(signal_value, signal_text);
    lv_obj_set_style_text_color(signal_value, lv_color_hex(COLOR_TEXT), 0);
    create_signal_bars(bottom, current_info.signal_percent);
    return panel;
}

static void create_data_row(lv_obj_t * parent, const char * name,
                            const char * value, bool last)
{
    lv_obj_t * row = lv_obj_create(parent);
    lv_obj_t * name_label;
    lv_obj_t * value_label;
    set_plain(row);
    lv_obj_set_size(row, lv_pct(100), 62);
    lv_obj_set_style_pad_hor(row, 0, 0);
    if(!last) {
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(COLOR_BORDER), 0);
    }
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    name_label = lv_label_create(row);
    lv_label_set_text(name_label, name);
    lv_obj_set_width(name_label, lv_pct(27));
    lv_obj_set_style_text_color(name_label, lv_color_hex(COLOR_MUTED), 0);

    value_label = lv_label_create(row);
    lv_label_set_text(value_label, value && value[0] ? value : "--");
    lv_obj_set_width(value_label, lv_pct(70));
    lv_label_set_long_mode(value_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(value_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(value_label, lv_color_hex(COLOR_TEXT), 0);
}

static lv_obj_t * create_identifiers_panel(lv_obj_t * parent)
{
    lv_obj_t * panel = create_panel(parent);
    lv_obj_set_height(panel, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 0, 0);
    create_section_title(panel, "SIM & DEVICE IDENTIFIERS");
    create_data_row(panel, "ICCID", current_info.iccid, false);
    create_data_row(panel, "IMSI", current_info.imsi, false);
    create_data_row(panel, "IMEI", current_info.imei, false);
    create_data_row(panel, "Firmware", current_info.firmware, true);
    return panel;
}

static lv_obj_t * create_connection_panel(lv_obj_t * parent)
{
    char signal[40];
    lv_obj_t * panel = create_panel(parent);
    lv_obj_set_height(panel, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 0, 0);
    if(current_info.signal_percent >= 0)
        snprintf(signal, sizeof(signal), "%d%% (%d dBm)",
                 current_info.signal_percent, current_info.signal_dbm);
    else
        snprintf(signal, sizeof(signal), "--");
    create_section_title(panel, "CONNECTION");
    create_data_row(panel, "Operator", current_info.operator_name, false);
    create_data_row(panel, "Network", current_info.registration, false);
    create_data_row(panel, "Signal", signal, true);
    return panel;
}

static lv_obj_t * create_device_panel(lv_obj_t * parent)
{
    lv_obj_t * panel = create_panel(parent);
    lv_obj_set_height(panel, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 0, 0);
    create_section_title(panel, "READER");
    create_data_row(panel, "Port", current_info.device, false);
    create_data_row(panel, "Status", current_info.message, true);
    return panel;
}

static void create_body(lv_obj_t * parent, bool wide)
{
    lv_obj_t * body = lv_obj_create(parent);
    lv_obj_t * left;
    lv_obj_t * right;
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_height(body, 0);
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 0, 0);
    lv_obj_set_style_radius(body, 0, 0);
    lv_obj_set_style_pad_all(body, wide ? 16 : 18, 0);
    lv_obj_set_style_pad_gap(body, wide ? 16 : 14, 0);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);

    if(!wide) {
        lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        create_overview_panel(body, false);
        create_identifiers_panel(body);
        create_connection_panel(body);
        create_device_panel(body);
        return;
    }

    lv_obj_set_scrollable(body, false);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    left = lv_obj_create(body);
    set_plain(left);
    lv_obj_set_width(left, lv_pct(38));
    lv_obj_set_height(left, lv_pct(100));
    create_overview_panel(left, true);

    right = lv_obj_create(body);
    set_plain(right);
    lv_obj_set_height(right, lv_pct(100));
    lv_obj_set_flex_grow(right, 1);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(right, 14, 0);
    lv_obj_set_scroll_dir(right, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(right, LV_SCROLLBAR_MODE_AUTO);
    create_identifiers_panel(right);
    create_connection_panel(right);
    create_device_panel(right);
}

static void render_screen(void)
{
    int32_t width = lv_obj_get_width(screen);
    int32_t height = lv_obj_get_height(screen);
    if(width <= 0 || height <= 0) return;
    bool wide = width > height;

    render_requested = false;
    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_text_font(screen, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(screen, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(screen, false);
    create_header(screen, wide);
    create_body(screen, wide);
}

/* ROTATION_FIX_1：尺寸事件直接更新布局，保留读取状态，不重新发送 AT 命令。 */
static void screen_size_changed(lv_event_t * event)
{
    if(lv_event_get_target_obj(event) != screen) return;
    render_screen();
}

static void ui_timer_callback(lv_timer_t * timer)
{
    cellular_info_t result;
    LV_UNUSED(timer);

    if(backend_initialized && cellular_backend_poll(&backend, &result)) {
        current_info = result;
        reading = false;
        render_requested = true;
    }

    if(render_requested) render_screen();
}

void app_ui_create(void)
{
    screen = lv_screen_active();
    set_initial_info();
    backend_initialized = cellular_backend_init(&backend) == 0;
    reading = backend_initialized;
    if(backend_initialized) {
        cellular_backend_request(&backend);
    }
    else {
        current_info.state = CELLULAR_STATE_ERROR;
        snprintf(current_info.registration, sizeof(current_info.registration), "Unavailable");
        snprintf(current_info.message, sizeof(current_info.message), "Reader could not start");
    }
    render_screen();
    lv_obj_add_event_cb(screen, screen_size_changed, LV_EVENT_SIZE_CHANGED, NULL);
    /* ROTATION_FIX_2：保留 100 ms 后台结果处理，移除窗口宽高轮询。 */
    ui_timer = lv_timer_create(ui_timer_callback, UI_POLL_PERIOD_MS, NULL);
    lv_timer_set_repeat_count(ui_timer, -1);
}
