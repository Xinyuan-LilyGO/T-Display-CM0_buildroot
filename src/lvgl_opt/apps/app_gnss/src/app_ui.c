#include "app_ui.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include <lvgl/lvgl.h>

#include "gnss_backend.h"

#define COLOR_BACKGROUND  0xF1F5F5
#define COLOR_SURFACE     0xFFFFFF
#define COLOR_TEXT        0x152125
#define COLOR_MUTED       0x66757A
#define COLOR_BORDER      0xD8E1E3
#define COLOR_NAVY        0x123C4A
#define COLOR_BLUE        0x276E83
#define COLOR_BLUE_DARK   0x1D5667
#define COLOR_SKY         0x58A7C2
#define COLOR_GREEN       0x17835F
#define COLOR_AMBER       0xC47B18
#define COLOR_RED         0xC94F45
#define COLOR_CORAL       0xE56A54

#define UPDATE_PERIOD_MS 200

static lv_obj_t * app_screen;
static lv_obj_t * header;
static lv_obj_t * body;
static lv_obj_t * position_panel;
static lv_obj_t * position_content;
static lv_obj_t * details_panel;
static lv_obj_t * radar;
static lv_obj_t * radar_spinner;
static lv_obj_t * radar_marker;
static lv_obj_t * status_pill;
static lv_obj_t * status_dot;
static lv_obj_t * status_label;
static lv_obj_t * latitude_label;
static lv_obj_t * longitude_label;
static lv_obj_t * altitude_label;
static lv_obj_t * speed_label;
static lv_obj_t * accuracy_label;
static lv_obj_t * heading_label;
static lv_obj_t * date_label;
static lv_obj_t * time_label;
static lv_obj_t * source_label;
static lv_obj_t * device_label;
static lv_obj_t * locate_button;
static lv_obj_t * locate_button_label;
static lv_timer_t * update_timer;
static bool layout_wide;
static bool layout_ready;
static uint32_t displayed_sequence;

static void set_plain_container(lv_obj_t * obj)
{
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
}

static void style_panel(lv_obj_t * obj, int32_t padding)
{
    lv_obj_set_style_radius(obj, 8, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, padding, 0);
    lv_obj_set_scrollable(obj, false);
}

static lv_obj_t * create_section_heading(lv_obj_t * parent, const char * title,
                                         const char * detail)
{
    lv_obj_t * row = lv_obj_create(parent);
    lv_obj_t * title_label;
    lv_obj_t * detail_label;

    set_plain_container(row);
    lv_obj_set_size(row, lv_pct(100), 24);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    title_label = lv_label_create(row);
    lv_label_set_text(title_label, title);
    lv_obj_set_style_text_font(title_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(title_label, lv_color_hex(COLOR_TEXT), 0);

    detail_label = lv_label_create(row);
    lv_label_set_text(detail_label, detail);
    lv_obj_set_style_text_color(detail_label, lv_color_hex(COLOR_MUTED), 0);
    return row;
}

static void set_status(const char * text, uint32_t color, uint32_t background)
{
    lv_label_set_text(status_label, text);
    lv_obj_set_style_bg_color(status_dot, lv_color_hex(color), 0);
    lv_obj_set_style_bg_color(status_pill, lv_color_hex(background), 0);
}

static void set_locate_button(bool enabled, const char * text)
{
    if(enabled) {
        lv_obj_clear_state(locate_button, LV_STATE_DISABLED);
        lv_obj_set_style_bg_color(locate_button, lv_color_hex(COLOR_BLUE), 0);
    }
    else {
        lv_obj_add_state(locate_button, LV_STATE_DISABLED);
        lv_obj_set_style_bg_color(locate_button, lv_color_hex(0xAAB6BA), 0);
    }
    lv_label_set_text(locate_button_label, text);
}

static void update_fix_values(const gnss_fix_t * fix)
{
    char latitude_hemisphere = fix->latitude < 0.0 ? 'S' : 'N';
    char longitude_hemisphere = fix->longitude < 0.0 ? 'W' : 'E';

    lv_label_set_text_fmt(latitude_label, "%.6f %c",
                          fabs(fix->latitude), latitude_hemisphere);
    lv_label_set_text_fmt(longitude_label, "%.6f %c",
                          fabs(fix->longitude), longitude_hemisphere);
    lv_label_set_text_fmt(altitude_label, "%.1f m", fix->altitude_m);
    lv_label_set_text_fmt(speed_label, "%.2f m/s", fix->speed_mps);
    if(isfinite(fix->accuracy_m)) {
        lv_label_set_text_fmt(accuracy_label, "%.1f m", fix->accuracy_m);
    }
    else {
        lv_label_set_text(accuracy_label, "--");
    }
    if(isfinite(fix->heading_deg)) {
        lv_label_set_text_fmt(heading_label, "%.1f deg", fix->heading_deg);
    }
    else {
        lv_label_set_text(heading_label, "--");
    }
    lv_label_set_text(date_label, fix->utc_date);
    lv_label_set_text(time_label, fix->utc_time);
}

static void clear_fix_values(void)
{
    lv_label_set_text(latitude_label, "--");
    lv_label_set_text(longitude_label, "--");
    lv_label_set_text(altitude_label, "--");
    lv_label_set_text(speed_label, "--");
    lv_label_set_text(accuracy_label, "--");
    lv_label_set_text(heading_label, "--");
    lv_label_set_text(date_label, "--");
    lv_label_set_text(time_label, "--");
    displayed_sequence = 0;
}

static void update_snapshot(lv_timer_t * timer)
{
    gnss_snapshot_t snapshot;
    LV_UNUSED(timer);

    gnss_backend_get_snapshot(&snapshot);
    lv_label_set_text(source_label, snapshot.message);
    lv_label_set_text_fmt(device_label, "%s%s",
                          snapshot.demo_mode ? "Demo - " : "", snapshot.device);

    switch(snapshot.state) {
        case GNSS_STATE_IDLE:
            set_status(snapshot.demo_mode ? "DEMO" : "READY",
                       snapshot.demo_mode ? COLOR_AMBER : COLOR_BLUE,
                       snapshot.demo_mode ? 0xFFF1DA : 0xE2F0F4);
            set_locate_button(true, LV_SYMBOL_GPS "  Locate");
            lv_obj_add_flag(radar_spinner, LV_OBJ_FLAG_HIDDEN);
            break;
        case GNSS_STATE_LOCATING:
            set_status("SEARCH", COLOR_AMBER, 0xFFF1DA);
            set_locate_button(false, LV_SYMBOL_GPS "  Locating");
            lv_obj_clear_flag(radar_spinner, LV_OBJ_FLAG_HIDDEN);
            break;
        case GNSS_STATE_FIXED:
            set_status("FIXED", COLOR_GREEN, 0xE1F3EC);
            set_locate_button(true, LV_SYMBOL_REFRESH "  Update fix");
            lv_obj_add_flag(radar_spinner, LV_OBJ_FLAG_HIDDEN);
            break;
        case GNSS_STATE_ERROR:
            set_status("ERROR", COLOR_RED, 0xFBE8E5);
            set_locate_button(true, LV_SYMBOL_REFRESH "  Retry");
            lv_obj_add_flag(radar_spinner, LV_OBJ_FLAG_HIDDEN);
            break;
        case GNSS_STATE_DISCONNECTED:
        default:
            set_status("OFFLINE", COLOR_MUTED, 0xE8EDEE);
            set_locate_button(true, LV_SYMBOL_REFRESH "  Connect");
            lv_obj_add_flag(radar_spinner, LV_OBJ_FLAG_HIDDEN);
            break;
    }

    lv_obj_set_style_bg_color(radar_marker,
                              lv_color_hex(snapshot.fix.valid ? COLOR_CORAL : COLOR_MUTED), 0);
    if(snapshot.fix.valid && snapshot.fix.sequence != displayed_sequence) {
        displayed_sequence = snapshot.fix.sequence;
        update_fix_values(&snapshot.fix);
    }
}

static void locate_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    (void)gnss_backend_request_fix();
    update_snapshot(NULL);
}

static void reconnect_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    gnss_backend_deinit();
    clear_fix_values();
    (void)gnss_backend_init(NULL);
    update_snapshot(NULL);
}

static lv_obj_t * create_radar_ring(lv_obj_t * parent, int32_t size,
                                    lv_opa_t opacity)
{
    lv_obj_t * ring = lv_obj_create(parent);
    lv_obj_set_size(ring, size, size);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ring, 1, 0);
    lv_obj_set_style_border_color(ring, lv_color_white(), 0);
    lv_obj_set_style_border_opa(ring, opacity, 0);
    lv_obj_set_style_pad_all(ring, 0, 0);
    lv_obj_center(ring);
    lv_obj_set_scrollable(ring, false);
    return ring;
}

static lv_obj_t * create_crosshair(lv_obj_t * parent, int32_t width,
                                   int32_t height)
{
    lv_obj_t * line = lv_obj_create(parent);
    lv_obj_set_size(line, width, height);
    lv_obj_set_style_radius(line, 1, 0);
    lv_obj_set_style_bg_color(line, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_30, 0);
    lv_obj_set_style_border_width(line, 0, 0);
    lv_obj_set_style_pad_all(line, 0, 0);
    lv_obj_center(line);
    lv_obj_set_scrollable(line, false);
    return line;
}

static lv_obj_t * create_radar(lv_obj_t * parent)
{
    lv_obj_t * north;

    radar = lv_obj_create(parent);
    lv_obj_set_size(radar, 180, 180);
    lv_obj_set_style_radius(radar, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(radar, lv_color_hex(COLOR_NAVY), 0);
    lv_obj_set_style_bg_opa(radar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(radar, 0, 0);
    lv_obj_set_style_pad_all(radar, 0, 0);
    lv_obj_set_scrollable(radar, false);

    create_radar_ring(radar, 136, LV_OPA_40);
    create_radar_ring(radar, 88, LV_OPA_30);
    create_crosshair(radar, 142, 1);
    create_crosshair(radar, 1, 142);

    north = lv_label_create(radar);
    lv_label_set_text(north, "N");
    lv_obj_set_style_text_color(north, lv_color_hex(COLOR_SKY), 0);
    lv_obj_set_style_text_font(north, &lv_font_montserrat_14, 0);
    lv_obj_align(north, LV_ALIGN_TOP_MID, 0, 10);

    radar_spinner = lv_spinner_create(radar);
    lv_obj_set_size(radar_spinner, 156, 156);
    lv_spinner_set_anim_params(radar_spinner, 1300, 95);
    lv_obj_set_style_arc_width(radar_spinner, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(radar_spinner, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(radar_spinner, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(radar_spinner, lv_color_hex(COLOR_SKY),
                               LV_PART_INDICATOR);
    lv_obj_center(radar_spinner);
    lv_obj_add_flag(radar_spinner, LV_OBJ_FLAG_HIDDEN);

    radar_marker = lv_obj_create(radar);
    lv_obj_set_size(radar_marker, 16, 16);
    lv_obj_set_style_radius(radar_marker, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(radar_marker, lv_color_hex(COLOR_MUTED), 0);
    lv_obj_set_style_bg_opa(radar_marker, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(radar_marker, 4, 0);
    lv_obj_set_style_border_color(radar_marker, lv_color_white(), 0);
    lv_obj_set_style_pad_all(radar_marker, 0, 0);
    lv_obj_center(radar_marker);
    lv_obj_set_scrollable(radar_marker, false);
    return radar;
}

static lv_obj_t * create_coordinate_group(lv_obj_t * parent)
{
    lv_obj_t * group = lv_obj_create(parent);
    lv_obj_t * caption;

    set_plain_container(group);
    lv_obj_set_width(group, 0);
    lv_obj_set_height(group, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(group, 1);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(group, 5, 0);

    caption = lv_label_create(group);
    lv_label_set_text(caption, "LATITUDE");
    lv_obj_set_style_text_color(caption, lv_color_hex(COLOR_MUTED), 0);

    latitude_label = lv_label_create(group);
    lv_label_set_text(latitude_label, "--");
    lv_obj_set_width(latitude_label, lv_pct(100));
    lv_label_set_long_mode(latitude_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(latitude_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(latitude_label, lv_color_hex(COLOR_TEXT), 0);

    caption = lv_label_create(group);
    lv_label_set_text(caption, "LONGITUDE");
    lv_obj_set_style_pad_top(caption, 11, 0);
    lv_obj_set_style_text_color(caption, lv_color_hex(COLOR_MUTED), 0);

    longitude_label = lv_label_create(group);
    lv_label_set_text(longitude_label, "--");
    lv_obj_set_width(longitude_label, lv_pct(100));
    lv_label_set_long_mode(longitude_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(longitude_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(longitude_label, lv_color_hex(COLOR_TEXT), 0);
    return group;
}

static lv_obj_t * create_metric(lv_obj_t * parent, const char * name,
                                lv_obj_t ** value, uint32_t accent)
{
    lv_obj_t * metric = lv_obj_create(parent);
    lv_obj_t * accent_line;
    lv_obj_t * content;
    lv_obj_t * caption;

    set_plain_container(metric);
    lv_obj_set_size(metric, lv_pct(49), 70);
    lv_obj_set_style_border_width(metric, 1, 0);
    lv_obj_set_style_border_side(metric, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(metric, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_pad_ver(metric, 8, 0);
    lv_obj_set_flex_flow(metric, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(metric, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(metric, 10, 0);

    accent_line = lv_obj_create(metric);
    lv_obj_set_size(accent_line, 3, 34);
    lv_obj_set_style_radius(accent_line, 2, 0);
    lv_obj_set_style_bg_color(accent_line, lv_color_hex(accent), 0);
    lv_obj_set_style_bg_opa(accent_line, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(accent_line, 0, 0);
    lv_obj_set_style_pad_all(accent_line, 0, 0);
    lv_obj_set_scrollable(accent_line, false);

    content = lv_obj_create(metric);
    set_plain_container(content);
    lv_obj_set_width(content, 0);
    lv_obj_set_height(content, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(content, 3, 0);

    caption = lv_label_create(content);
    lv_label_set_text(caption, name);
    lv_obj_set_style_text_color(caption, lv_color_hex(COLOR_MUTED), 0);

    *value = lv_label_create(content);
    lv_label_set_text(*value, "--");
    lv_obj_set_width(*value, lv_pct(100));
    lv_label_set_long_mode(*value, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(*value, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_text_font(*value, &lv_font_montserrat_14, 0);
    return metric;
}

static void create_header(lv_obj_t * screen)
{
    lv_obj_t * title_group;
    lv_obj_t * title;
    lv_obj_t * subtitle;
    lv_obj_t * refresh;
    lv_obj_t * refresh_icon;

    header = lv_obj_create(screen);
    lv_obj_set_size(header, lv_pct(100), 88);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_bg_color(header, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(header, 1, 0);
    lv_obj_set_style_border_side(header, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(header, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_pad_hor(header, 20, 0);
    lv_obj_set_style_pad_ver(header, 12, 0);
    lv_obj_set_style_pad_column(header, 10, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(header, false);

    title_group = lv_obj_create(header);
    set_plain_container(title_group);
    lv_obj_set_width(title_group, 0);
    lv_obj_set_height(title_group, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(title_group, 1);
    lv_obj_set_flex_flow(title_group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(title_group, 2, 0);

    title = lv_label_create(title_group);
    lv_label_set_text(title, LV_SYMBOL_GPS "  GNSS");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(COLOR_NAVY), 0);

    subtitle = lv_label_create(title_group);
    lv_label_set_text(subtitle, "Satellite positioning");
    lv_obj_set_style_text_color(subtitle, lv_color_hex(COLOR_MUTED), 0);

    status_pill = lv_obj_create(header);
    lv_obj_set_size(status_pill, 92, 34);
    lv_obj_set_style_radius(status_pill, 8, 0);
    lv_obj_set_style_border_width(status_pill, 0, 0);
    lv_obj_set_style_pad_all(status_pill, 8, 0);
    lv_obj_set_flex_flow(status_pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status_pill, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status_pill, 6, 0);
    lv_obj_set_scrollable(status_pill, false);

    status_dot = lv_obj_create(status_pill);
    lv_obj_set_size(status_dot, 8, 8);
    lv_obj_set_style_radius(status_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(status_dot, 0, 0);
    lv_obj_set_style_pad_all(status_dot, 0, 0);
    lv_obj_set_scrollable(status_dot, false);

    status_label = lv_label_create(status_pill);
    lv_label_set_text(status_label, "START");
    lv_obj_set_style_text_color(status_label, lv_color_hex(COLOR_TEXT), 0);

    refresh = lv_button_create(header);
    lv_obj_set_size(refresh, 40, 40);
    lv_obj_set_style_radius(refresh, 8, 0);
    lv_obj_set_style_bg_color(refresh, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_color(refresh, lv_color_hex(COLOR_BORDER), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(refresh, 1, 0);
    lv_obj_set_style_border_color(refresh, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_shadow_width(refresh, 0, 0);
    lv_obj_add_event_cb(refresh, reconnect_clicked, LV_EVENT_CLICKED, NULL);

    refresh_icon = lv_label_create(refresh);
    lv_label_set_text(refresh_icon, LV_SYMBOL_REFRESH);
    lv_obj_set_style_text_color(refresh_icon, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_center(refresh_icon);
}

static void create_position_panel(lv_obj_t * parent)
{
    position_panel = lv_obj_create(parent);
    style_panel(position_panel, 18);
    lv_obj_set_width(position_panel, lv_pct(100));
    lv_obj_set_height(position_panel, 350);
    lv_obj_set_flex_flow(position_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(position_panel, 14, 0);

    create_section_heading(position_panel, "CURRENT POSITION", "WGS84");

    position_content = lv_obj_create(position_panel);
    set_plain_container(position_content);
    lv_obj_set_width(position_content, lv_pct(100));
    lv_obj_set_height(position_content, 0);
    lv_obj_set_flex_grow(position_content, 1);
    lv_obj_set_flex_flow(position_content, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(position_content, LV_FLEX_ALIGN_SPACE_EVENLY,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(position_content, 18, 0);

    create_radar(position_content);
    create_coordinate_group(position_content);

    device_label = lv_label_create(position_panel);
    lv_label_set_text(device_label, "/dev/ttyACM0");
    lv_obj_set_width(device_label, lv_pct(100));
    lv_label_set_long_mode(device_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(device_label, lv_color_hex(COLOR_MUTED), 0);
}

static void create_details_panel(lv_obj_t * parent)
{
    lv_obj_t * metrics;
    lv_obj_t * utc_row;
    lv_obj_t * utc_group;
    lv_obj_t * caption;

    details_panel = lv_obj_create(parent);
    style_panel(details_panel, 16);
    lv_obj_set_width(details_panel, lv_pct(100));
    lv_obj_set_height(details_panel, 408);
    lv_obj_set_flex_flow(details_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(details_panel, 9, 0);

    create_section_heading(details_panel, "FIX DETAILS", "live result");

    metrics = lv_obj_create(details_panel);
    set_plain_container(metrics);
    lv_obj_set_size(metrics, lv_pct(100), 142);
    lv_obj_set_flex_flow(metrics, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(metrics, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(metrics, 2, 0);

    create_metric(metrics, "Altitude", &altitude_label, COLOR_BLUE);
    create_metric(metrics, "Speed", &speed_label, COLOR_GREEN);
    create_metric(metrics, "Accuracy", &accuracy_label, COLOR_CORAL);
    create_metric(metrics, "Heading", &heading_label, COLOR_AMBER);

    utc_row = lv_obj_create(details_panel);
    set_plain_container(utc_row);
    lv_obj_set_size(utc_row, lv_pct(100), 56);
    lv_obj_set_style_border_width(utc_row, 1, 0);
    lv_obj_set_style_border_side(utc_row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(utc_row, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_flex_flow(utc_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(utc_row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    utc_group = lv_obj_create(utc_row);
    set_plain_container(utc_group);
    lv_obj_set_size(utc_group, lv_pct(58), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(utc_group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(utc_group, 3, 0);
    caption = lv_label_create(utc_group);
    lv_label_set_text(caption, "DATE - UTC");
    lv_obj_set_style_text_color(caption, lv_color_hex(COLOR_MUTED), 0);
    date_label = lv_label_create(utc_group);
    lv_label_set_text(date_label, "--");
    lv_obj_set_style_text_color(date_label, lv_color_hex(COLOR_TEXT), 0);

    utc_group = lv_obj_create(utc_row);
    set_plain_container(utc_group);
    lv_obj_set_size(utc_group, lv_pct(40), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(utc_group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(utc_group, 3, 0);
    caption = lv_label_create(utc_group);
    lv_label_set_text(caption, "TIME");
    lv_obj_set_style_text_color(caption, lv_color_hex(COLOR_MUTED), 0);
    time_label = lv_label_create(utc_group);
    lv_label_set_text(time_label, "--");
    lv_obj_set_style_text_color(time_label, lv_color_hex(COLOR_TEXT), 0);

    source_label = lv_label_create(details_panel);
    lv_label_set_text(source_label, "Starting receiver");
    lv_obj_set_width(source_label, lv_pct(100));
    lv_label_set_long_mode(source_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(source_label, lv_color_hex(COLOR_MUTED), 0);

    locate_button = lv_button_create(details_panel);
    lv_obj_set_size(locate_button, lv_pct(100), 52);
    lv_obj_set_style_radius(locate_button, 8, 0);
    lv_obj_set_style_bg_color(locate_button, lv_color_hex(COLOR_BLUE), 0);
    lv_obj_set_style_bg_color(locate_button, lv_color_hex(COLOR_BLUE_DARK),
                              LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(locate_button, 0, 0);
    lv_obj_set_style_border_width(locate_button, 0, 0);
    lv_obj_add_event_cb(locate_button, locate_clicked, LV_EVENT_CLICKED, NULL);

    locate_button_label = lv_label_create(locate_button);
    lv_label_set_text(locate_button_label, LV_SYMBOL_GPS "  Locate");
    lv_obj_set_style_text_color(locate_button_label, lv_color_white(), 0);
    lv_obj_center(locate_button_label);
}

static void apply_layout(bool wide)
{
    if(!layout_ready) return;
    layout_wide = wide;

    lv_obj_set_height(header, wide ? 72 : 88);
    lv_obj_set_style_pad_hor(header, wide ? 18 : 20, 0);
    lv_obj_set_style_pad_ver(header, wide ? 8 : 12, 0);

    lv_obj_set_style_pad_all(body, wide ? 14 : 16, 0);
    lv_obj_set_style_pad_row(body, wide ? 0 : 14, 0);
    lv_obj_set_style_pad_column(body, wide ? 14 : 0, 0);
    lv_obj_set_flex_flow(body, wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(body, !wide);
    lv_obj_set_scroll_dir(body, wide ? LV_DIR_NONE : LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, wide ? LV_SCROLLBAR_MODE_OFF
                                        : LV_SCROLLBAR_MODE_AUTO);

    lv_obj_set_width(position_panel, wide ? lv_pct(55) : lv_pct(100));
    lv_obj_set_height(position_panel, wide ? lv_pct(100) : 350);
    lv_obj_set_width(details_panel, wide ? 0 : lv_pct(100));
    lv_obj_set_height(details_panel, wide ? lv_pct(100) : 408);
    lv_obj_set_flex_grow(details_panel, wide ? 1 : 0);

    lv_obj_set_size(radar, wide ? 180 : 166, wide ? 180 : 166);
}

static void screen_size_changed(lv_event_t * event)
{
    lv_obj_t * screen = lv_event_get_target_obj(event);
    bool wide = lv_obj_get_width(screen) > lv_obj_get_height(screen);
    if(wide != layout_wide) apply_layout(wide);
}

void app_ui_create(void)
{
    bool wide;

    app_screen = lv_screen_active();
    wide = lv_obj_get_width(app_screen) > lv_obj_get_height(app_screen);
    lv_obj_clean(app_screen);
    lv_obj_set_style_bg_color(app_screen, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(app_screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(app_screen, 0, 0);
    lv_obj_set_style_text_color(app_screen, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_text_font(app_screen, &lv_font_montserrat_14, 0);
    lv_obj_set_flex_flow(app_screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(app_screen, false);

    create_header(app_screen);

    body = lv_obj_create(app_screen);
    set_plain_container(body);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_height(body, 0);
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    create_position_panel(body);
    create_details_panel(body);

    layout_ready = true;
    apply_layout(wide);
    lv_obj_add_event_cb(app_screen, screen_size_changed,
                        LV_EVENT_SIZE_CHANGED, NULL);

    displayed_sequence = 0;
    (void)gnss_backend_init(NULL);
    update_timer = lv_timer_create(update_snapshot, UPDATE_PERIOD_MS, NULL);
    lv_timer_set_repeat_count(update_timer, -1);
    update_snapshot(update_timer);
}

void app_ui_destroy(void)
{
    if(update_timer != NULL) {
        lv_timer_delete(update_timer);
        update_timer = NULL;
    }
    gnss_backend_deinit();
    layout_ready = false;
}
