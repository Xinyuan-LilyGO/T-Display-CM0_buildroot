#include "app_ui.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <lvgl/lvgl.h>

#define BG 0xF1F5F9
#define SURFACE 0xFFFFFF
#define TEXT 0x172B42
#define MUTED 0x63758A
#define ACCENT 0x2563EB
#define SOFT 0xE8F0FF
#define BORDER 0xDCE5EF
#define ERROR 0xBE3C42
#define RX_COLOR 0x138768
#define HISTORY_COUNT 32

static ble_backend_t * backend;
static ble_status_t status;
static lv_obj_t * screen, * body, * controls, * monitor, * keyboard;
static lv_obj_t * state_label, * notice, * counters, * log_list, * log_hint;
static lv_obj_t * start_button, * stop_button, * send_button, * input;
static lv_obj_t * input_mode, * line_ending, * display_mode;
static lv_obj_t * subtitle, * guide, * send_caption, * send_hint;
static lv_timer_t * refresh_timer;
static lv_group_t * input_group;
static bool exit_requested;
static char previous_message[256];
static ble_event_t history[HISTORY_COUNT];
static size_t history_count, history_head;

static void layout(void);
static void refresh(lv_timer_t * timer);

static void plain(lv_obj_t * obj)
{
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
}

static lv_obj_t * label(lv_obj_t * parent, const char * text, uint32_t color)
{
    lv_obj_t * obj = lv_label_create(parent);
    lv_label_set_text(obj, text);
    lv_obj_set_width(obj, lv_pct(100));
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    return obj;
}

static lv_obj_t * row(lv_obj_t * parent)
{
    lv_obj_t * obj = lv_obj_create(parent);
    plain(obj);
    lv_obj_set_size(obj, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(obj, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(obj, 8, 0);
    return obj;
}

static lv_obj_t * button(lv_obj_t * parent, const char * text, lv_event_cb_t callback, bool primary)
{
    lv_obj_t * obj = lv_button_create(parent);
    lv_obj_set_size(obj, 0, 44);
    lv_obj_set_flex_grow(obj, 1);
    lv_obj_set_style_radius(obj, 8, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 6, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(primary ? ACCENT : SOFT), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_text_color(obj, lv_color_hex(primary ? SURFACE : ACCENT), 0);
    lv_obj_t * caption = label(obj, text, primary ? SURFACE : ACCENT);
    lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(caption);
    lv_obj_add_event_cb(obj, callback, LV_EVENT_CLICKED, NULL);
    return obj;
}

static void enabled(lv_obj_t * obj, bool value)
{
    if(value) lv_obj_remove_state(obj, LV_STATE_DISABLED);
    else lv_obj_add_state(obj, LV_STATE_DISABLED);
}

static void show_notice(const char * text, bool error)
{
    lv_label_set_text(notice, text);
    lv_obj_set_style_text_color(notice, lv_color_hex(error ? ERROR : MUTED), 0);
}

static void hide_keyboard(void)
{
    lv_keyboard_set_textarea(keyboard, NULL);
    lv_obj_set_hidden(keyboard, true);
    layout();
}

static void close_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    exit_requested = true;
}

static void start_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    ble_backend_start(backend);
    refresh(NULL);
}

static void stop_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    ble_backend_stop(backend);
    refresh(NULL);
}

static const char * send_blocker(void)
{
    if(!backend) return "Bluetooth is unavailable. Reopen the app to retry.";
    if(status.busy) return "Wait for BLE to finish starting or stopping.";
    if(!status.active) return "Tap Start, then connect using a BLE app on your phone.";
    if(status.sending) return "Wait for the current send to finish.";
    if(!status.subscribed) return "On your phone: enable Notify on 6E400003... to receive data.";
    return NULL;
}

static void send_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    ble_backend_snapshot(backend, &status);
    const char * blocker = send_blocker();
    if(blocker) {
        show_notice(blocker, false);
        return;
    }
    uint8_t data[BLE_MAX_PAYLOAD];
    size_t size;
    char error[128];
    if(!ble_parse_payload(lv_textarea_get_text(input), lv_dropdown_get_selected(input_mode) == 1,
        lv_dropdown_get_selected(line_ending), data, &size, error, sizeof(error))) {
        show_notice(error, true);
        return;
    }
    if(!ble_backend_send(backend, data, size)) {
        /* The phone may unsubscribe between the snapshot and the send. */
        refresh(NULL);
        blocker = send_blocker();
        show_notice(blocker ? blocker : "Unable to start sending. Please try again.", true);
        return;
    }
    hide_keyboard();
    refresh(NULL);
}

static void input_event(lv_event_t * event)
{
    lv_event_code_t code = lv_event_get_code(event);
    if(code == LV_EVENT_CLICKED) {
        lv_keyboard_set_textarea(keyboard, input);
        lv_obj_set_hidden(keyboard, false);
        layout();
        lv_obj_scroll_to_view(input, LV_ANIM_OFF);
    }
    else if(code == LV_EVENT_READY) send_clicked(event);
    else if(code == LV_EVENT_CANCEL) hide_keyboard();
}

static void keyboard_event(lv_event_t * event)
{
    lv_event_code_t code = lv_event_get_code(event);
    if(code == LV_EVENT_READY || code == LV_EVENT_CANCEL) hide_keyboard();
}

static void input_mode_changed(lv_event_t * event)
{
    LV_UNUSED(event);
    lv_textarea_set_placeholder_text(input, lv_dropdown_get_selected(input_mode) ? "48 65 6C 6C 6F" : "Hello from LILYGO");
}

static void render_history(void)
{
    lv_obj_clean(log_list);
    bool hex = lv_dropdown_get_selected(display_mode) == 1;
    if(!history_count) label(log_list, "Received and sent data will appear here.", MUTED);
    for(size_t i = 0; i < history_count; ++i) {
        const ble_event_t * event = &history[(history_head + i) % HISTORY_COUNT];
        char payload[BLE_MAX_PAYLOAD * 4 + 1];
        char caption[64];
        ble_format_payload(event->data, event->size, hex, payload, sizeof(payload));
        lv_obj_t * item = lv_obj_create(log_list);
        lv_obj_set_size(item, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(item, lv_color_hex(event->tx ? SOFT : 0xEAF6F1), 0);
        lv_obj_set_style_border_width(item, 0, 0);
        lv_obj_set_style_radius(item, 8, 0);
        lv_obj_set_style_pad_all(item, 10, 0);
        lv_obj_set_style_pad_row(item, 5, 0);
        lv_obj_set_flex_flow(item, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_scrollable(item, false);
        snprintf(caption, sizeof(caption), "%s  /  %lu bytes", event->tx ? "TX > Phone" : "RX < Phone", (unsigned long)event->size);
        label(item, caption, event->tx ? ACCENT : RX_COLOR);
        label(item, event->size ? payload : "(empty write)", TEXT);
    }
    lv_obj_update_layout(log_list);
    lv_obj_scroll_to_y(log_list, LV_COORD_MAX, LV_ANIM_OFF);
}

static void display_mode_changed(lv_event_t * event)
{
    LV_UNUSED(event);
    render_history();
}

static void clear_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    history_count = history_head = 0;
    ble_event_t pending;
    while(ble_backend_poll(backend, &pending)) { }
    render_history();
}

static lv_obj_t * dropdown(lv_obj_t * parent, const char * options)
{
    lv_obj_t * obj = lv_dropdown_create(parent);
    lv_dropdown_set_options(obj, options);
    lv_obj_set_width(obj, 0);
    lv_obj_set_flex_grow(obj, 1);
    lv_obj_set_style_radius(obj, 8, 0);
    return obj;
}

static lv_obj_t * panel(lv_obj_t * parent)
{
    lv_obj_t * obj = lv_obj_create(parent);
    lv_obj_set_style_bg_color(obj, lv_color_hex(SURFACE), 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(BORDER), 0);
    lv_obj_set_style_radius(obj, 12, 0);
    lv_obj_set_style_pad_all(obj, 16, 0);
    lv_obj_set_style_pad_row(obj, 12, 0);
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(obj, LV_DIR_VER);
    return obj;
}

static void layout(void)
{
    if(!body || !keyboard) return;
    int width = lv_obj_get_width(screen);
    int height = lv_obj_get_height(screen);
    bool wide = width >= 800 && width > height;
    int padding = width < 400 ? 10 : 18;
    lv_obj_set_style_pad_all(body, padding, 0);
    lv_obj_set_style_pad_row(body, 14, 0);
    lv_obj_set_style_pad_column(body, 14, 0);
    lv_obj_set_flex_flow(body, wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(controls, wide ? lv_pct(46) : lv_pct(100));
    lv_obj_set_height(controls, wide ? lv_pct(100) : LV_SIZE_CONTENT);
    lv_obj_set_width(monitor, wide ? 0 : lv_pct(100));
    lv_obj_set_flex_grow(monitor, wide ? 1 : 0);
    lv_obj_set_height(monitor, wide ? lv_pct(100) : 400);
    lv_obj_set_style_pad_all(controls, wide ? 12 : 16, 0);
    lv_obj_set_style_pad_row(controls, wide ? 6 : 12, 0);
    lv_obj_set_height(input, wide ? 60 : 88);
    lv_obj_set_hidden(subtitle, wide);
    lv_obj_set_hidden(guide, wide);
    lv_obj_set_hidden(send_caption, wide);
    lv_obj_set_height(keyboard, height < 600 ? height * 2 / 5 : 220);
}

static void resized(lv_event_t * event)
{
    LV_UNUSED(event);
    layout();
}

static void refresh(lv_timer_t * timer)
{
    LV_UNUSED(timer);
    ble_backend_snapshot(backend, &status);
    const char * state = status.busy ? "Working..." : status.subscribed ? "Phone subscribed" :
        status.active ? "Waiting for phone Notify" : status.error ? "BLE unavailable" : "BLE stopped";
    lv_label_set_text_fmt(state_label, "%s%s%s", state, status.adapter[0] ? "  /  " : "", status.adapter);
    lv_obj_set_style_text_color(state_label, lv_color_hex(status.error ? ERROR : ACCENT), 0);
    if(strcmp(previous_message, status.message) != 0) {
        snprintf(previous_message, sizeof(previous_message), "%s", status.message);
        show_notice(status.message, status.error);
    }
    enabled(start_button, backend && !status.active && !status.busy);
    enabled(stop_button, backend && (status.active || status.busy));
    /* Keep Send reachable while waiting for Notify so it can explain how to
     * subscribe. The click handler and backend still require a subscriber. */
    enabled(send_button, backend && status.active && !status.busy && !status.sending);
    const char * hint = send_blocker();
    if(!hint) hint = "Phone ready to receive. Up to 512 bytes per send.";
    if(strcmp(lv_label_get_text(send_hint), hint) != 0) lv_label_set_text(send_hint, hint);
    lv_label_set_text_fmt(counters, "TX  %" PRIu64 " B     RX  %" PRIu64 " B", status.tx_bytes, status.rx_bytes);
    lv_label_set_text_fmt(log_hint, "Last %d records | Queue overflow: %" PRIu64, HISTORY_COUNT, status.dropped_events);
    ble_event_t event;
    bool changed = false;
    for(int i = 0; i < 64 && ble_backend_poll(backend, &event); ++i) {
        if(history_count == HISTORY_COUNT) {
            history_head = (history_head + 1) % HISTORY_COUNT;
            --history_count;
        }
        history[(history_head + history_count++) % HISTORY_COUNT] = event;
        changed = true;
    }
    if(changed) render_history();
}

void app_ui_create(ble_backend_t * new_backend)
{
    backend = new_backend;
    exit_requested = false;
    history_head = history_count = 0;
    previous_message[0] = '\0';
    screen = lv_screen_active();
    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(BG), 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(TEXT), 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_pad_row(screen, 0, 0);
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(screen, false);

    input_group = lv_group_create();
    lv_group_set_default(input_group);
    lv_indev_t * device = NULL;
    while((device = lv_indev_get_next(device))) {
        if(lv_indev_get_type(device) == LV_INDEV_TYPE_KEYPAD || lv_indev_get_type(device) == LV_INDEV_TYPE_ENCODER)
            lv_indev_set_group(device, input_group);
    }

    lv_obj_t * header = row(screen);
    lv_obj_set_height(header, 64);
    lv_obj_set_style_pad_hor(header, 18, 0);
    lv_obj_set_style_bg_color(header, lv_color_hex(SURFACE), 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    lv_obj_t * title = label(header, LV_SYMBOL_BLUETOOTH "  BLE", TEXT);
    lv_obj_set_width(title, 0);
    lv_obj_set_flex_grow(title, 1);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_t * close = button(header, "Close", close_clicked, false);
    lv_obj_set_width(close, 76);
    lv_obj_set_flex_grow(close, 0);

    body = lv_obj_create(screen);
    plain(body);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_height(body, 0);
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_scrollable(body, true);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);

    controls = panel(body);
    lv_obj_t * name = label(controls, BLE_DEVICE_NAME, TEXT);
    lv_obj_set_style_text_font(name, &lv_font_montserrat_20, 0);
    subtitle = label(controls, "Phone connection / Nordic UART", MUTED);
    state_label = label(controls, "BLE stopped", ACCENT);
    lv_obj_t * actions = row(controls);
    start_button = button(actions, "Start", start_clicked, true);
    stop_button = button(actions, "Stop", stop_clicked, false);
    notice = label(controls, "", MUTED);
    guide = label(controls, "1. Start, then connect to " BLE_DEVICE_NAME " in nRF Connect.\n"
                    "2. Enable Notify on 6E400003... to receive device data.\n"
                    "3. Write to 6E400002... to send to this device.", MUTED);
    send_caption = label(controls, "Send to phone", TEXT);
    lv_obj_t * formats = row(controls);
    input_mode = dropdown(formats, "Text\nHex");
    line_ending = dropdown(formats, "No ending\nLF\nCRLF");
    lv_obj_add_event_cb(input_mode, input_mode_changed, LV_EVENT_VALUE_CHANGED, NULL);
    input = lv_textarea_create(controls);
    lv_obj_set_size(input, lv_pct(100), 88);
    lv_textarea_set_max_length(input, BLE_MAX_PAYLOAD * 3);
    lv_textarea_set_placeholder_text(input, "Hello from LILYGO");
    lv_obj_add_event_cb(input, input_event, LV_EVENT_ALL, NULL);
    actions = row(controls);
    send_button = button(actions, "Send", send_clicked, true);
    send_hint = label(controls, "", MUTED);

    monitor = panel(body);
    lv_obj_t * heading = label(monitor, "Transfer log", TEXT);
    lv_obj_set_style_text_font(heading, &lv_font_montserrat_20, 0);
    counters = label(monitor, "TX  0 B     RX  0 B", ACCENT);
    lv_obj_t * log_actions = row(monitor);
    display_mode = dropdown(log_actions, "Text view\nHex view");
    lv_obj_add_event_cb(display_mode, display_mode_changed, LV_EVENT_VALUE_CHANGED, NULL);
    button(log_actions, "Clear", clear_clicked, false);
    log_list = lv_obj_create(monitor);
    plain(log_list);
    lv_obj_set_width(log_list, lv_pct(100));
    lv_obj_set_height(log_list, 0);
    lv_obj_set_flex_grow(log_list, 1);
    lv_obj_set_flex_flow(log_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(log_list, 8, 0);
    lv_obj_set_scrollable(log_list, true);
    lv_obj_set_scroll_dir(log_list, LV_DIR_VER);
    log_hint = label(monitor, "", MUTED);

    keyboard = lv_keyboard_create(screen);
    lv_obj_set_hidden(keyboard, true);
    lv_obj_add_event_cb(keyboard, keyboard_event, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(screen, resized, LV_EVENT_SIZE_CHANGED, NULL);
    layout();
    render_history();
    refresh(NULL);
    refresh_timer = lv_timer_create(refresh, 100, NULL);
}

bool app_ui_exit_requested(void) { return exit_requested; }

void app_ui_destroy(void)
{
    if(refresh_timer) { lv_timer_delete(refresh_timer); refresh_timer = NULL; }
    lv_obj_remove_event_cb(screen, resized);
    lv_group_set_default(NULL);
    lv_obj_clean(screen);
    lv_group_delete(input_group);
    input_group = NULL;
    body = controls = monitor = keyboard = NULL;
}
