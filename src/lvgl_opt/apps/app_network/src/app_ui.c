#include "app_ui.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lvgl/lvgl.h>

#include "network_backend.h"
#include "network_speed.h"

#define COLOR_BACKGROUND 0xF1F5F4
#define COLOR_SURFACE    0xFFFFFF
#define COLOR_TEXT       0x17211E
#define COLOR_MUTED      0x687570
#define COLOR_BORDER     0xD8E2DE
#define COLOR_ACCENT     0x167A58
#define COLOR_ACCENT_DARK 0x0F6246
#define COLOR_BLUE       0x32749A
#define COLOR_BLUE_SOFT  0xE5F1F6
#define COLOR_GREEN      0x238B62
#define COLOR_GREEN_SOFT 0xE2F4EB
#define COLOR_AMBER      0xB9791C
#define COLOR_AMBER_SOFT 0xFFF2DA
#define COLOR_RED        0xC5504A
#define COLOR_RED_SOFT   0xFBE9E7

#define UI_POLL_PERIOD_MS 2000
#define DETAIL_COUNT 9

static lv_obj_t * screen;
static lv_obj_t * status_pill;
static lv_obj_t * status_dot;
static lv_obj_t * status_label;
static lv_obj_t * summary_status;
static lv_obj_t * summary_message;
static lv_obj_t * test_result;
static lv_obj_t * test_button;
static lv_obj_t * test_button_label;
static lv_obj_t * speed_button;
static lv_obj_t * speed_button_label;
static lv_obj_t * speed_values;
static lv_obj_t * speed_message;
static lv_obj_t * interface_count_label;
static lv_obj_t * interface_rows[NETWORK_MAX_INTERFACES];
static lv_obj_t * interface_names[NETWORK_MAX_INTERFACES];
static lv_obj_t * interface_details[NETWORK_MAX_INTERFACES];
static lv_obj_t * interface_states[NETWORK_MAX_INTERFACES];
static lv_obj_t * detail_values[DETAIL_COUNT];
static lv_timer_t * update_timer;
static network_snapshot_t snapshot;
static char test_message[NETWORK_TEXT_SIZE];

static void set_plain(lv_obj_t * object)
{
    lv_obj_set_style_bg_opa(object, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_set_style_pad_all(object, 0, 0);
    lv_obj_set_style_radius(object, 0, 0);
    lv_obj_set_scrollable(object, false);
}

static void style_panel(lv_obj_t * panel, int32_t padding)
{
    lv_obj_set_style_radius(panel, 9, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_shadow_width(panel, 0, 0);
    lv_obj_set_style_pad_all(panel, padding, 0);
    lv_obj_set_scrollable(panel, false);
}

static lv_obj_t * create_heading(lv_obj_t * parent, const char * title,
                                 const char * detail)
{
    lv_obj_t * row = lv_obj_create(parent);
    lv_obj_t * title_label;
    lv_obj_t * detail_label;

    set_plain(row);
    lv_obj_set_size(row, lv_pct(100), 26);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    title_label = lv_label_create(row);
    lv_label_set_text(title_label, title);
    lv_obj_set_style_text_color(title_label, lv_color_hex(COLOR_TEXT), 0);

    detail_label = lv_label_create(row);
    lv_label_set_text(detail_label, detail);
    lv_obj_set_style_text_color(detail_label, lv_color_hex(COLOR_MUTED), 0);
    return row;
}

static void set_status_view(const char * text, uint32_t color, uint32_t background)
{
    lv_label_set_text(status_label, text);
    lv_label_set_text(summary_status, text);
    lv_obj_set_style_bg_color(status_dot, lv_color_hex(color), 0);
    lv_obj_set_style_bg_color(status_pill, lv_color_hex(background), 0);
}

static void set_test_button_enabled(bool enabled)
{
    if(enabled) {
        lv_obj_clear_state(test_button, LV_STATE_DISABLED);
        lv_obj_set_style_bg_color(test_button,
                                  lv_color_hex(COLOR_ACCENT), 0);
        lv_label_set_text(test_button_label, LV_SYMBOL_REFRESH "  Test again");
    }
    else {
        lv_obj_add_state(test_button, LV_STATE_DISABLED);
        lv_obj_set_style_bg_color(test_button,
                                  lv_color_hex(0xAAB8B2), 0);
        lv_label_set_text(test_button_label, "Testing...");
    }
}

static void update_summary_view(void)
{
    bool busy = snapshot.test_state == NETWORK_TEST_DHCP ||
                snapshot.test_state == NETWORK_TEST_STATIC ||
                snapshot.test_state == NETWORK_TEST_PING;
    switch(snapshot.test_state) {
        case NETWORK_TEST_DHCP_OK:
            set_status_view("DHCP OK", COLOR_GREEN, COLOR_GREEN_SOFT); break;
        case NETWORK_TEST_PC_OK:
            set_status_view("PC PASS", COLOR_GREEN, COLOR_GREEN_SOFT); break;
        case NETWORK_TEST_FAILED:
            set_status_view("FAIL", COLOR_RED, COLOR_RED_SOFT); break;
        case NETWORK_TEST_WAITING:
            set_status_view("OFFLINE", COLOR_RED, COLOR_RED_SOFT); break;
        default:
            set_status_view("TESTING", COLOR_AMBER, COLOR_AMBER_SOFT); break;
    }
    lv_label_set_text(summary_message, snapshot.message);
    lv_label_set_text(test_result, "System DHCP first; no lease -> test PC fallback");
    const network_speed_result_t *speed = network_speed_result();
    set_test_button_enabled(!busy && !speed->busy);
    if(speed_button) {
        if(snapshot.test_state != NETWORK_TEST_PC_OK && !speed->busy)
            lv_obj_add_state(speed_button, LV_STATE_DISABLED);
        else lv_obj_clear_state(speed_button, LV_STATE_DISABLED);
        lv_label_set_text(speed_button_label, speed->busy ? "Cancel" : "Speed test");
        char upload[32] = "--", download[32] = "--";
        if(snapshot.test_state == NETWORK_TEST_PC_OK && speed->upload_mbps >= 0)
            snprintf(upload, sizeof(upload), "%.1f Mbps", speed->upload_mbps);
        if(snapshot.test_state == NETWORK_TEST_PC_OK && speed->download_mbps >= 0)
            snprintf(download, sizeof(download), "%.1f Mbps", speed->download_mbps);
        lv_label_set_text_fmt(speed_values, "Upload: %s\nDownload: %s", upload, download);
        lv_label_set_text(speed_message,
            snapshot.test_state == NETWORK_TEST_DHCP_OK ? "DHCP mode: speed test disabled" :
            snapshot.test_state != NETWORK_TEST_PC_OK && !speed->busy ?
                "Speed test available after PC PASS" : speed->message);
    }
}

static void format_bytes(char * text, size_t text_size, uint64_t value)
{
    if(value >= 1024ULL * 1024ULL * 1024ULL)
        snprintf(text, text_size, "%.1f GB", (double)value / (1024.0 * 1024.0 * 1024.0));
    else if(value >= 1024ULL * 1024ULL)
        snprintf(text, text_size, "%.1f MB", (double)value / (1024.0 * 1024.0));
    else if(value >= 1024ULL)
        snprintf(text, text_size, "%.1f KB", (double)value / 1024.0);
    else
        snprintf(text, text_size, "%llu B", (unsigned long long)value);
}

static void update_interface_view(void)
{
    int index;
    int selected = snapshot.interface_count > 0 ? 0 : -1;
    /* Prefer the interface being tested, rather than readdir's first entry. */
    const char *configured = getenv("APP_NETWORK_INTERFACE");
    if(configured == NULL || configured[0] == '\0') configured = "enu1u1";
    for(int i = 0; i < snapshot.interface_count; ++i)
        if(strcmp(snapshot.interfaces[i].name, configured) == 0) selected = i;
    char detail[160];
    char state[16];
    char traffic[96];

    lv_label_set_text_fmt(interface_count_label, "%d found",
                          snapshot.interface_count);
    for(index = 0; index < NETWORK_MAX_INTERFACES; ++index) {
        if(index >= snapshot.interface_count) {
            lv_obj_set_hidden(interface_rows[index], true);
            continue;
        }
        network_interface_t * interface = &snapshot.interfaces[index];
        lv_obj_set_hidden(interface_rows[index], false);
        lv_label_set_text(interface_names[index], interface->name);
        snprintf(detail, sizeof(detail), "%s  |  %s  |  %s",
                 interface->ipv4[0] != '\0' ? interface->ipv4 : "No IPv4",
                 interface->speed_mbps > 0 ? "Link speed available" : "Speed unknown",
                 interface->duplex[0] != '\0' ? interface->duplex : "duplex unknown");
        lv_label_set_text(interface_details[index], detail);
        if(interface->carrier && interface->admin_up && interface->ipv4[0] != '\0') {
            snprintf(state, sizeof(state), "IP SET");
            lv_obj_set_style_text_color(interface_states[index],
                                        lv_color_hex(COLOR_GREEN), 0);
        }
        else if(interface->carrier && interface->admin_up) {
            snprintf(state, sizeof(state), "LINK");
            lv_obj_set_style_text_color(interface_states[index],
                                        lv_color_hex(COLOR_BLUE), 0);
        }
        else {
            snprintf(state, sizeof(state), "DOWN");
            lv_obj_set_style_text_color(interface_states[index],
                                        lv_color_hex(COLOR_MUTED), 0);
        }
        lv_label_set_text(interface_states[index], state);
    }

    if(selected < 0) {
        static const char * empty_details[DETAIL_COUNT] = {
            "--", "--", "--", "--", "--", "--", "--", "--", "--"
        };
        for(index = 0; index < DETAIL_COUNT; ++index)
            lv_label_set_text(detail_values[index], empty_details[index]);
        return;
    }

    {
        network_interface_t * interface = &snapshot.interfaces[selected];
        char speed[32];
        char link[32];

        snprintf(speed, sizeof(speed), "%s",
                 interface->speed_mbps > 0 ? "" : "Unknown");
        if(interface->speed_mbps > 0)
            snprintf(speed, sizeof(speed), "%d Mbps", interface->speed_mbps);
        snprintf(link, sizeof(link), "%s / %s",
                 interface->carrier ? "Cable connected" : "No cable",
                 interface->operstate[0] != '\0' ? interface->operstate : "unknown");
        lv_label_set_text(detail_values[0], interface->name);
        lv_label_set_text(detail_values[1], link);
        lv_label_set_text(detail_values[2],
                          interface->mac[0] != '\0' ? interface->mac : "Unknown");
        lv_label_set_text(detail_values[3],
                          interface->ipv4[0] != '\0' ? interface->ipv4 : "Not assigned");
        lv_label_set_text(detail_values[4],
                          interface->gateway[0] != '\0' ? interface->gateway : "Not found");
        lv_label_set_text(detail_values[5], speed);
        lv_label_set_text(detail_values[6],
                          interface->duplex[0] != '\0' ? interface->duplex : "Unknown");
        format_bytes(traffic, sizeof(traffic), interface->rx_bytes);
        snprintf(detail, sizeof(detail), "RX %s  /  ", traffic);
        format_bytes(traffic, sizeof(traffic), interface->tx_bytes);
        snprintf(detail + strlen(detail), sizeof(detail) - strlen(detail), "TX %s", traffic);
        lv_label_set_text(detail_values[7], detail);
        lv_label_set_text(detail_values[8], interface->netmask[0] ? interface->netmask : "--");
    }
}

static void refresh_snapshot(void)
{
    network_test_state_t previous_state = snapshot.test_state;
    (void)network_backend_read(&snapshot);
    network_speed_poll(&snapshot);
    /* Start once per successful check, not every poll. Cancellation or failure
     * leaves the result visible until a manual retry or a new port check. */
    if(previous_state != NETWORK_TEST_PC_OK &&
       snapshot.test_state == NETWORK_TEST_PC_OK)
        network_speed_start(&snapshot);
    if(status_label == NULL) return;
    update_summary_view();
    update_interface_view();
}

static void test_clicked(lv_event_t * event)
{
    LV_UNUSED(event);

    set_test_button_enabled(false);
    network_backend_test(&snapshot, test_message, sizeof(test_message));
    update_summary_view();
    update_interface_view();
}

static lv_obj_t * create_test_button(lv_obj_t * parent)
{
    lv_obj_t * button = lv_button_create(parent);

    test_button = button;

    lv_obj_set_size(button, 0, 48);
    lv_obj_set_flex_grow(button, 1);
    lv_obj_set_style_radius(button, 8, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(COLOR_ACCENT), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(COLOR_ACCENT_DARK), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_border_width(button, 0, 0);
    lv_obj_add_event_cb(button, test_clicked, LV_EVENT_CLICKED, NULL);

    test_button_label = lv_label_create(button);
    lv_label_set_text(test_button_label, LV_SYMBOL_REFRESH "  Test again");
    lv_obj_set_style_text_color(test_button_label, lv_color_white(), 0);
    lv_obj_center(test_button_label);
    return button;
}

static void speed_clicked(lv_event_t *event)
{
    LV_UNUSED(event);
    if(network_speed_result()->busy) network_speed_cancel();
    else network_speed_start(&snapshot);
    update_summary_view();
}

static void create_speed_controls(lv_obj_t *parent)
{
    lv_obj_t *group = lv_obj_create(parent);
    set_plain(group);
    lv_obj_set_size(group, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(group, 4, 0);
    create_heading(group, "NETWORK SPEED", "board <-> PC");

    lv_obj_t *row = lv_obj_create(group);
    set_plain(row);
    lv_obj_set_size(row, lv_pct(100), 44);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 12, 0);
    speed_button = lv_button_create(row);
    lv_obj_set_size(speed_button, 110, 40);
    lv_obj_set_style_bg_color(speed_button, lv_color_hex(COLOR_BLUE), 0);
    lv_obj_add_event_cb(speed_button, speed_clicked, LV_EVENT_CLICKED, NULL);
    speed_button_label = lv_label_create(speed_button);
    lv_label_set_text(speed_button_label, "Speed test");
    lv_obj_center(speed_button_label);
    speed_values = lv_label_create(row);
    lv_label_set_text(speed_values, "Upload: --\nDownload: --");
    lv_obj_set_width(speed_values, 0);
    lv_obj_set_flex_grow(speed_values, 1);
    speed_message = lv_label_create(group);
    lv_obj_set_width(speed_message, lv_pct(100));
    lv_label_set_long_mode(speed_message, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(speed_message, lv_color_hex(COLOR_MUTED), 0);
    lv_obj_set_style_text_font(speed_message, &lv_font_montserrat_12, 0);
    lv_label_set_text(speed_message, "PC: run iperf3 -s (TCP 5201)");
}

static lv_obj_t * create_overview_panel(lv_obj_t * parent, bool wide)
{
    lv_obj_t * panel = lv_obj_create(parent);
    lv_obj_t * button_row;

    lv_obj_set_width(panel, lv_pct(100));
    lv_obj_set_height(panel, wide ? 0 : LV_SIZE_CONTENT);
    if(wide) lv_obj_set_flex_grow(panel, 1);
    style_panel(panel, wide ? 22 : 20);
    lv_obj_set_scrollable(panel, true);
    lv_obj_set_scroll_dir(panel, LV_DIR_VER);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(panel, wide ? 14 : 12, 0);

    create_heading(panel, "PORT TEST", "wired Ethernet");

    summary_status = lv_label_create(panel);
    lv_label_set_text(summary_status, "OFFLINE");
    /* The shared target configuration enables Montserrat 12/14/20 only. */
    lv_obj_set_style_text_font(summary_status, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(summary_status, lv_color_hex(COLOR_TEXT), 0);

    summary_message = lv_label_create(panel);
    lv_label_set_text(summary_message, "Reading interface status...");
    lv_obj_set_width(summary_message, lv_pct(100));
    lv_label_set_long_mode(summary_message, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(summary_message, lv_color_hex(COLOR_MUTED), 0);

    button_row = lv_obj_create(panel);
    set_plain(button_row);
    lv_obj_set_width(button_row, lv_pct(100));
    lv_obj_set_height(button_row, 48);
    lv_obj_set_flex_flow(button_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(button_row, 10, 0);
    create_test_button(button_row);

    test_result = lv_label_create(panel);
    lv_label_set_text(test_result, "Press Test to check cable, link and IPv4 setup.");
    lv_obj_set_width(test_result, lv_pct(100));
    lv_label_set_long_mode(test_result, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(test_result, lv_color_hex(COLOR_MUTED), 0);
    create_speed_controls(panel);
    return panel;
}

static lv_obj_t * create_interfaces_panel(lv_obj_t * parent, bool wide)
{
    lv_obj_t * panel = lv_obj_create(parent);
    int index;

    lv_obj_set_width(panel, lv_pct(100));
    lv_obj_set_height(panel, LV_SIZE_CONTENT);
    style_panel(panel, wide ? 18 : 16);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(panel, 8, 0);

    create_heading(panel, "WIRED INTERFACES", "live status");
    interface_count_label = lv_label_create(panel);
    lv_label_set_text(interface_count_label, "0 found");
    lv_obj_set_style_text_color(interface_count_label, lv_color_hex(COLOR_MUTED), 0);

    for(index = 0; index < NETWORK_MAX_INTERFACES; ++index) {
        lv_obj_t * row = lv_obj_create(panel);
        lv_obj_t * text_column;

        set_plain(row);
        lv_obj_set_width(row, lv_pct(100));
        lv_obj_set_height(row, wide ? 58 : 68);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_hor(row, 8, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(COLOR_BORDER), 0);

        text_column = lv_obj_create(row);
        set_plain(text_column);
        lv_obj_set_width(text_column, 0);
        lv_obj_set_flex_grow(text_column, 1);
        lv_obj_set_height(text_column, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(text_column, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(text_column, 3, 0);

        interface_names[index] = lv_label_create(text_column);
        lv_label_set_text(interface_names[index], "--");
        lv_obj_set_style_text_color(interface_names[index], lv_color_hex(COLOR_TEXT), 0);
        interface_details[index] = lv_label_create(text_column);
        lv_label_set_text(interface_details[index], "--");
        lv_obj_set_width(interface_details[index], lv_pct(100));
        lv_label_set_long_mode(interface_details[index], LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(interface_details[index], lv_color_hex(COLOR_MUTED), 0);

        interface_states[index] = lv_label_create(row);
        lv_label_set_text(interface_states[index], "DOWN");
        lv_obj_set_style_text_color(interface_states[index], lv_color_hex(COLOR_MUTED), 0);
        interface_rows[index] = row;
    }
    return panel;
}

static lv_obj_t * create_details_panel(lv_obj_t * parent, bool wide)
{
    static const char * const names[DETAIL_COUNT] = {
        "Interface", "Link", "MAC", "IPv4", "Gateway",
        "Speed", "Duplex", "Traffic", "Mask"
    };
    /* Preserve snapshot indexes; short fields share a row. */
    static const int fields[][2] = {{0, 5}, {1, -1}, {2, -1},
                                    {3, 8}, {4, 6}, {7, -1}};
    lv_obj_t * panel = lv_obj_create(parent);
    lv_obj_set_size(panel, lv_pct(100), LV_SIZE_CONTENT);
    style_panel(panel, 14);
    lv_obj_set_style_pad_ver(panel, 10, 0);
    lv_obj_set_style_pad_row(panel, 0, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    create_heading(panel, "SELECTED INTERFACE", "details");
    for(int r = 0; r < 6; ++r) {
        lv_obj_t *row = lv_obj_create(panel);
        set_plain(row);
        lv_obj_set_size(row, lv_pct(100), wide ? 34 : 38);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START,
                             LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 18, 0);
        if(r < 5) {
            lv_obj_set_style_border_width(row, 1, 0);
            lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
            lv_obj_set_style_border_color(row, lv_color_hex(COLOR_BORDER), 0);
        }
        for(int c = 0; c < 2 && fields[r][c] >= 0; ++c) {
            int index = fields[r][c];
            lv_obj_t *cell = lv_obj_create(row);
            set_plain(cell);
            lv_obj_set_size(cell, 0, lv_pct(100));
            lv_obj_set_flex_grow(cell, 1);
            lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_START,
                                 LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(cell, 8, 0);
            lv_obj_t *label = lv_label_create(cell);
            lv_label_set_text(label, names[index]);
            lv_obj_set_style_text_color(label, lv_color_hex(COLOR_MUTED), 0);
            detail_values[index] = lv_label_create(cell);
            lv_label_set_text(detail_values[index], "--");
            lv_obj_set_width(detail_values[index], 0);
            lv_obj_set_flex_grow(detail_values[index], 1);
            lv_label_set_long_mode(detail_values[index], LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_style_text_align(detail_values[index], LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_set_style_text_color(detail_values[index], lv_color_hex(COLOR_TEXT), 0);
        }
    }
    return panel;
}
static void create_header(bool wide)
{
    lv_obj_t * header = lv_obj_create(screen);
    lv_obj_t * title_group;
    lv_obj_t * title;
    lv_obj_t * subtitle;

    lv_obj_set_size(header, lv_pct(100), wide ? 74 : 88);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_bg_color(header, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(header, 1, 0);
    lv_obj_set_style_border_side(header, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(header, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_pad_hor(header, wide ? 20 : 22, 0);
    lv_obj_set_style_pad_ver(header, wide ? 10 : 14, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(header, false);

    title_group = lv_obj_create(header);
    set_plain(title_group);
    lv_obj_set_width(title_group, 0);
    lv_obj_set_height(title_group, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(title_group, 1);
    lv_obj_set_flex_flow(title_group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(title_group, 3, 0);
    title = lv_label_create(title_group);
    lv_label_set_text(title, "network");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(COLOR_TEXT), 0);
    subtitle = lv_label_create(title_group);
    lv_label_set_text(subtitle, "Wired network port diagnostics");
    lv_obj_set_style_text_color(subtitle, lv_color_hex(COLOR_MUTED), 0);

    status_pill = lv_obj_create(header);
    lv_obj_set_size(status_pill, wide ? 106 : 98, 36);
    lv_obj_set_style_radius(status_pill, 8, 0);
    lv_obj_set_style_bg_color(status_pill, lv_color_hex(COLOR_RED_SOFT), 0);
    lv_obj_set_style_bg_opa(status_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(status_pill, 0, 0);
    lv_obj_set_style_pad_all(status_pill, 8, 0);
    lv_obj_set_flex_flow(status_pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status_pill, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status_pill, 7, 0);
    lv_obj_set_scrollable(status_pill, false);
    status_dot = lv_obj_create(status_pill);
    lv_obj_set_size(status_dot, 9, 9);
    lv_obj_set_style_radius(status_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(status_dot, lv_color_hex(COLOR_RED), 0);
    lv_obj_set_style_bg_opa(status_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(status_dot, 0, 0);
    lv_obj_set_style_pad_all(status_dot, 0, 0);
    status_label = lv_label_create(status_pill);
    lv_label_set_text(status_label, "OFFLINE");
    lv_obj_set_style_text_color(status_label, lv_color_hex(COLOR_TEXT), 0);
}

static void create_body(bool wide)
{
    lv_obj_t * body = lv_obj_create(screen);
    lv_obj_t * left;
    lv_obj_t * right;

    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_height(body, 0);
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 0, 0);
    lv_obj_set_style_radius(body, 0, 0);
    lv_obj_set_style_pad_all(body, wide ? 16 : 18, 0);
    lv_obj_set_style_pad_row(body, 14, 0);
    lv_obj_set_style_pad_column(body, 14, 0);

    if(!wide) {
        lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_scroll_dir(body, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
        create_overview_panel(body, false);
        create_interfaces_panel(body, false);
        create_details_panel(body, false);
        return;
    }

    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(body, false);

    left = lv_obj_create(body);
    set_plain(left);
    lv_obj_set_width(left, 0);
    lv_obj_set_height(left, lv_pct(100));
    lv_obj_set_flex_grow(left, 2);
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
    create_overview_panel(left, true);

    right = lv_obj_create(body);
    set_plain(right);
    lv_obj_set_width(right, 0);
    lv_obj_set_height(right, lv_pct(100));
    lv_obj_set_flex_grow(right, 3);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(right, 12, 0);
    lv_obj_set_scroll_dir(right, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(right, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_scrollable(right, true);
    create_interfaces_panel(right, true);
    create_details_panel(right, true);
}

static void render_screen(void)
{
    int32_t width = lv_obj_get_width(screen);
    int32_t height = lv_obj_get_height(screen);

    if(width <= 0 || height <= 0) return;
    bool wide = width > height && width >= 560;
    lv_obj_clean(screen);
    memset(interface_rows, 0, sizeof(interface_rows));
    memset(interface_names, 0, sizeof(interface_names));
    memset(interface_details, 0, sizeof(interface_details));
    memset(interface_states, 0, sizeof(interface_states));
    memset(detail_values, 0, sizeof(detail_values));
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_text_font(screen, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(screen, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(screen, false);
    create_header(wide);
    create_body(wide);
    update_summary_view();
    update_interface_view();
}

/* ROTATION_FIX_1：屏幕尺寸事件直接更新布局，沿用已有网络数据，不重新发起测试。 */
static void screen_size_changed(lv_event_t * event)
{
    if(lv_event_get_target_obj(event) != screen) return;
    render_screen();
}

static void update_timer_callback(lv_timer_t * timer)
{
    LV_UNUSED(timer);
    refresh_snapshot();
}

void app_ui_create(void)
{
    screen = lv_screen_active();
    memset(&snapshot, 0, sizeof(snapshot));
    refresh_snapshot();
    render_screen();
    lv_obj_add_event_cb(screen, screen_size_changed, LV_EVENT_SIZE_CHANGED, NULL);
    /* ROTATION_FIX_2：保留 2000 ms 网络状态刷新，移除窗口宽高轮询。 */
    update_timer = lv_timer_create(update_timer_callback, UI_POLL_PERIOD_MS, NULL);
    lv_timer_set_repeat_count(update_timer, -1);
}
