#include "app_ui.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lvgl/lvgl.h>

#include "lora_backend.h"

#define COLOR_BG       0xF3F6F5
#define COLOR_SURFACE  0xFFFFFF
#define COLOR_TEXT     0x182426
#define COLOR_MUTED    0x687779
#define COLOR_BORDER   0xD5DFDF
#define COLOR_TEAL     0x087D73
#define COLOR_TEAL_DK  0x05635D
#define COLOR_SKY      0x2A8BA2
#define COLOR_AMBER    0xC57A1B
#define COLOR_RED      0xC64B45
#define COLOR_GREEN    0x23835D

static lv_obj_t * screen;
static lv_obj_t * status_pill;
static lv_obj_t * status_dot;
static lv_obj_t * status_label;
static lv_obj_t * message_label;
static lv_obj_t * metrics_label;
static lv_obj_t * send_button;
static lv_obj_t * receive_button;
static lv_obj_t * send_button_label;
static lv_obj_t * receive_button_label;
static lv_obj_t * frequency_dropdown;
static lv_obj_t * bandwidth_dropdown;
static lv_obj_t * sf_dropdown;
static lv_obj_t * cr_dropdown;
static lv_obj_t * apply_button;
static lv_obj_t * settings_panel;
static lv_obj_t * activity_panel;
static lv_timer_t * update_timer;

static const char * frequencies = "433\n868\n915\n923\n2450";
static const char * bandwidths = "62.5\n125\n250\n500";
static const char * spreading_factors = "5\n6\n7\n8\n9\n10\n11\n12";
static const char * coding_rates = "5\n6\n7\n8";

static void plain(lv_obj_t * obj)
{
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
}

static void panel_style(lv_obj_t * obj)
{
    lv_obj_set_style_bg_color(obj, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_radius(obj, 8, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 16, 0);
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(obj, 10, 0);
    lv_obj_set_scrollable(obj, false);
}

static lv_obj_t * label(lv_obj_t * parent, const char * text, const lv_font_t * font,
                        uint32_t color)
{
    lv_obj_t * item = lv_label_create(parent);
    lv_label_set_text(item, text);
    lv_obj_set_style_text_font(item, font, 0);
    lv_obj_set_style_text_color(item, lv_color_hex(color), 0);
    return item;
}

static void set_status(const char * text, uint32_t color, uint32_t background)
{
    lv_label_set_text(status_label, text);
    lv_obj_set_style_bg_color(status_dot, lv_color_hex(color), 0);
    lv_obj_set_style_bg_color(status_pill, lv_color_hex(background), 0);
}

static void update_button_state(const lora_snapshot_t * snapshot)
{
    bool sending = snapshot->state == LORA_STATE_SENDING;
    bool receiving = snapshot->state == LORA_STATE_RECEIVING;
    bool busy = sending || receiving;
    lv_label_set_text(send_button_label, snapshot->state == LORA_STATE_SENDING ?
                      "Sending" : "Send");
    lv_label_set_text(receive_button_label, snapshot->state == LORA_STATE_RECEIVING ?
                      "Receiving" : "Receive");
    lv_obj_set_style_bg_color(send_button,
                              lv_color_hex(sending ? COLOR_RED : COLOR_TEAL), 0);
    lv_obj_set_style_bg_color(receive_button,
                              lv_color_hex(receiving ? COLOR_RED : COLOR_SKY), 0);

    if(snapshot->configured) {
        lv_obj_clear_state(send_button, LV_STATE_DISABLED);
        lv_obj_clear_state(receive_button, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(send_button, LV_STATE_DISABLED);
        lv_obj_add_state(receive_button, LV_STATE_DISABLED);
    }

    lv_obj_t * settings[] = {frequency_dropdown, bandwidth_dropdown,
                             sf_dropdown, cr_dropdown, apply_button};
    for(size_t i = 0; i < sizeof(settings) / sizeof(settings[0]); i++) {
        if(busy) lv_obj_add_state(settings[i], LV_STATE_DISABLED);
        else lv_obj_clear_state(settings[i], LV_STATE_DISABLED);
    }
}

static void update_snapshot(lv_timer_t * timer)
{
    lora_snapshot_t snapshot;
    LV_UNUSED(timer);
    lora_backend_poll();
    lora_backend_get_snapshot(&snapshot);
    if(snapshot.state == LORA_STATE_ERROR) {
        set_status("ERROR", COLOR_RED, 0xFBE8E5);
    } else if(snapshot.state == LORA_STATE_RECEIVING ||
              snapshot.state == LORA_STATE_SENDING) {
        set_status(snapshot.state == LORA_STATE_RECEIVING ? "RX" : "TX",
                   COLOR_SKY, 0xE2F0F4);
    } else if(snapshot.configured) {
        set_status("READY", COLOR_GREEN, 0xE1F3EC);
    } else {
        set_status("OFFLINE", COLOR_MUTED, 0xE8EDEE);
    }

    if(snapshot.last_error) {
        lv_label_set_text_fmt(message_label, "%s\nError: %d\nSend: %s\nReceived: %s",
                              snapshot.message, snapshot.last_error,
                              snapshot.last_tx[0] ? snapshot.last_tx : "--",
                              snapshot.last_rx[0] ? snapshot.last_rx : "--");
        lv_obj_set_style_text_color(message_label, lv_color_hex(COLOR_RED), 0);
    } else {
        lv_label_set_text_fmt(message_label, "%s\nSend: %s\nReceived: %s",
                              snapshot.message,
                              snapshot.last_tx[0] ? snapshot.last_tx : "--",
                              snapshot.last_rx[0] ? snapshot.last_rx : "--");
        lv_obj_set_style_text_color(message_label, lv_color_hex(COLOR_MUTED), 0);
    }
    lv_label_set_text_fmt(metrics_label, "TX %lu   RX %lu   RSSI %+.1f dBm   SNR %+.1f dB",
                          (unsigned long)snapshot.tx_count,
                          (unsigned long)snapshot.rx_count,
                          snapshot.rssi_dbm, snapshot.snr_db);
    update_button_state(&snapshot);
}

static int selected_int(lv_obj_t * dropdown, int fallback)
{
    char text[16];
    lv_dropdown_get_selected_str(dropdown, text, sizeof(text));
    char * end = NULL;
    long value = strtol(text, &end, 10);
    return end == text ? fallback : (int)value;
}

static float selected_float(lv_obj_t * dropdown, float fallback)
{
    char text[16];
    lv_dropdown_get_selected_str(dropdown, text, sizeof(text));
    char * end = NULL;
    float value = strtof(text, &end);
    return end == text ? fallback : value;
}

static void apply_config(lv_event_t * event)
{
    lora_config_t config;
    LV_UNUSED(event);
    config.frequency_mhz = selected_float(frequency_dropdown, 915.0f);
    config.bandwidth_khz = selected_float(bandwidth_dropdown, 500.0f);
    config.spreading_factor = (uint8_t)selected_int(sf_dropdown, 7);
    config.coding_rate = (uint8_t)selected_int(cr_dropdown, 7);
    config.power_dbm = 2;
    (void)lora_backend_apply_config(&config);
    update_snapshot(NULL);
}

static void send_clicked(lv_event_t * event)
{
    lora_snapshot_t snapshot;
    LV_UNUSED(event);
    lora_backend_get_snapshot(&snapshot);
    if(snapshot.state == LORA_STATE_SENDING) {
        (void)lora_backend_cancel_send();
        update_snapshot(NULL);
        return;
    }
    if(snapshot.state == LORA_STATE_RECEIVING) {
        if(lora_backend_stop_receive() != 0) {
            update_snapshot(NULL);
            return;
        }
    }
    (void)lora_backend_send("qwe789");
    update_snapshot(NULL);
}

static void receive_clicked(lv_event_t * event)
{
    lora_snapshot_t snapshot;
    LV_UNUSED(event);
    lora_backend_get_snapshot(&snapshot);
    if(snapshot.state == LORA_STATE_RECEIVING) {
        (void)lora_backend_stop_receive();
        update_snapshot(NULL);
        return;
    }
    if(snapshot.state == LORA_STATE_SENDING) {
        if(lora_backend_cancel_send() != 0) {
            update_snapshot(NULL);
            return;
        }
    }
    (void)lora_backend_start_receive();
    update_snapshot(NULL);
}

static lv_obj_t * create_dropdown(lv_obj_t * parent, const char * name,
                                  const char * options, uint16_t selected)
{
    lv_obj_t * row = lv_obj_create(parent);
    lv_obj_t * title;
    lv_obj_t * dropdown;
    plain(row);
    lv_obj_set_size(row, lv_pct(100), 54);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    title = label(row, name, &lv_font_montserrat_14, COLOR_MUTED);
    LV_UNUSED(title);
    dropdown = lv_dropdown_create(row);
    lv_dropdown_set_options(dropdown, options);
    lv_dropdown_set_selected(dropdown, selected);
    lv_obj_set_width(dropdown, 150);
    lv_obj_set_style_radius(dropdown, 6, 0);
    lv_obj_set_style_border_width(dropdown, 1, 0);
    lv_obj_set_style_border_color(dropdown, lv_color_hex(COLOR_BORDER), 0);
    return dropdown;
}

static void create_header(void)
{
    lv_obj_t * header = lv_obj_create(screen);
    lv_obj_t * group;
    lv_obj_t * title;
    plain(header);
    lv_obj_set_size(header, lv_pct(100), 76);
    lv_obj_set_style_pad_hor(header, 20, 0);
    lv_obj_set_style_pad_ver(header, 12, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    group = lv_obj_create(header);
    plain(group);
    lv_obj_set_size(group, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_COLUMN);
    title = label(group, LV_SYMBOL_WIFI "  LoRa Radio", &lv_font_montserrat_20, COLOR_TEXT);
    lv_obj_set_style_text_color(title, lv_color_hex(COLOR_TEAL_DK), 0);
    label(group, "Long-range radio", &lv_font_montserrat_14, COLOR_MUTED);

    status_pill = lv_obj_create(header);
    lv_obj_set_size(status_pill, 104, 34);
    lv_obj_set_style_radius(status_pill, 8, 0);
    lv_obj_set_style_pad_all(status_pill, 8, 0);
    lv_obj_set_style_border_width(status_pill, 0, 0);
    lv_obj_set_flex_flow(status_pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status_pill, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status_pill, 6, 0);
    status_dot = lv_obj_create(status_pill);
    lv_obj_set_size(status_dot, 8, 8);
    lv_obj_set_style_radius(status_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(status_dot, 0, 0);
    status_label = label(status_pill, "START", &lv_font_montserrat_14, COLOR_TEXT);
}

static void create_settings(void)
{
    lv_obj_t * heading;
    lv_obj_t * apply;
    settings_panel = lv_obj_create(screen);
    panel_style(settings_panel);
    heading = label(settings_panel, "Radio profile", &lv_font_montserrat_20, COLOR_TEXT);
    lv_obj_set_width(heading, lv_pct(100));
    lv_obj_set_style_pad_bottom(heading, 8, 0);
    frequency_dropdown = create_dropdown(settings_panel, "Frequency (MHz)", frequencies, 2);
    bandwidth_dropdown = create_dropdown(settings_panel, "Bandwidth (kHz)", bandwidths, 3);
    sf_dropdown = create_dropdown(settings_panel, "Spreading factor", spreading_factors, 2);
    cr_dropdown = create_dropdown(settings_panel, "Coding rate 4/", coding_rates, 2);
    apply = lv_btn_create(settings_panel);
    apply_button = apply;
    lv_obj_set_size(apply, lv_pct(100), 44);
    lv_obj_set_style_bg_color(apply, lv_color_hex(COLOR_TEAL), 0);
    lv_obj_set_style_radius(apply, 6, 0);
    lv_obj_add_event_cb(apply, apply_config, LV_EVENT_CLICKED, NULL);
    lv_obj_center(label(apply, "Apply profile", &lv_font_montserrat_14, COLOR_SURFACE));
}

static void create_activity(void)
{
    lv_obj_t * heading;
    lv_obj_t * debug_box;
    lv_obj_t * actions;
    activity_panel = lv_obj_create(screen);
    panel_style(activity_panel);
    heading = label(activity_panel, "Activity", &lv_font_montserrat_20, COLOR_TEXT);
    lv_obj_set_width(heading, lv_pct(100));
    lv_obj_set_style_pad_bottom(heading, 8, 0);
    debug_box = lv_obj_create(activity_panel);
    lv_obj_set_size(debug_box, lv_pct(100), 132);
    lv_obj_set_style_bg_color(debug_box, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_bg_opa(debug_box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(debug_box, 1, 0);
    lv_obj_set_style_border_color(debug_box, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_radius(debug_box, 6, 0);
    lv_obj_set_style_pad_all(debug_box, 12, 0);
    lv_obj_set_scrollable(debug_box, false);
    message_label = label(debug_box, "Starting...\nSend: --\nReceived: --",
                          &lv_font_montserrat_14, COLOR_MUTED);
    lv_obj_set_width(message_label, lv_pct(100));
    lv_label_set_long_mode(message_label, LV_LABEL_LONG_MODE_WRAP);
    actions = lv_obj_create(activity_panel);
    plain(actions);
    lv_obj_set_size(actions, lv_pct(100), 48);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(actions, 10, 0);
    send_button = lv_btn_create(actions);
    receive_button = lv_btn_create(actions);
    lv_obj_set_width(send_button, 0);
    lv_obj_set_width(receive_button, 0);
    lv_obj_set_flex_grow(send_button, 1);
    lv_obj_set_flex_grow(receive_button, 1);
    lv_obj_set_style_bg_color(send_button, lv_color_hex(COLOR_TEAL), 0);
    lv_obj_set_style_bg_color(receive_button, lv_color_hex(COLOR_SKY), 0);
    lv_obj_set_style_radius(send_button, 6, 0);
    lv_obj_set_style_radius(receive_button, 6, 0);
    send_button_label = label(send_button, "Send", &lv_font_montserrat_14, COLOR_SURFACE);
    receive_button_label = label(receive_button, "Receive", &lv_font_montserrat_14, COLOR_SURFACE);
    lv_obj_center(send_button_label);
    lv_obj_center(receive_button_label);
    lv_obj_add_event_cb(send_button, send_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(receive_button, receive_clicked, LV_EVENT_CLICKED, NULL);
    metrics_label = label(activity_panel, "TX 0   RX 0   RSSI --   SNR --", &lv_font_montserrat_14, COLOR_MUTED);
    lv_obj_set_width(metrics_label, lv_pct(100));
    lv_label_set_long_mode(metrics_label, LV_LABEL_LONG_MODE_DOTS);
}

static void update_layout(void)
{
    lv_coord_t width = lv_obj_get_width(screen);
    lv_coord_t height = lv_obj_get_height(screen);
    bool landscape = width > height;
    if(width <= 0 || height <= 0) return;

    if(landscape) {
        lv_coord_t panel_width = (width > 48) ? (width - 48) / 2 : 1;
        lv_coord_t panel_height = (height > 108) ? height - 108 : 1;
        lv_obj_set_pos(settings_panel, 16, 92);
        lv_obj_set_pos(activity_panel, 32 + panel_width, 92);
        lv_obj_set_size(settings_panel, panel_width, panel_height);
        lv_obj_set_size(activity_panel, panel_width, panel_height);
    } else {
        lv_coord_t panel_width = (width > 32) ? width - 32 : 1;
        lv_coord_t settings_height = 416;
        lv_coord_t activity_y = 524;
        lv_coord_t activity_height = (height > activity_y + 16) ?
                                     height - activity_y - 16 : 320;
        lv_obj_set_pos(settings_panel, 16, 92);
        lv_obj_set_pos(activity_panel, 16, activity_y);
        lv_obj_set_size(settings_panel, panel_width, settings_height);
        lv_obj_set_size(activity_panel, panel_width, activity_height);
    }
}

/* ROTATION_FIX_1：尺寸变化时直接调整现有面板，取消定时检查宽高。 */
static void screen_size_changed(lv_event_t * event)
{
    LV_UNUSED(event);
    update_layout();
}

void app_ui_create(void)
{
    lora_config_t config = {915.0f, 500.0f, 7, 7, 2};
    screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_scrollbar_mode(screen, LV_SCROLLBAR_MODE_OFF);
    lv_scr_load(screen);
    create_header();
    create_settings();
    create_activity();
    update_layout();
    lv_obj_add_event_cb(screen, screen_size_changed, LV_EVENT_SIZE_CHANGED, NULL);
    (void)lora_backend_init(&config);
    /* ROTATION_FIX_2：保留 250 ms 定时器，只负责 LoRa 收发状态更新。 */
    update_timer = lv_timer_create(update_snapshot, 250, NULL);
}

void app_ui_destroy(void)
{
    if(update_timer != NULL) lv_timer_del(update_timer);
    if(screen != NULL) lv_obj_remove_event_cb(screen, screen_size_changed);
    lora_backend_deinit();
    update_timer = NULL;
}
