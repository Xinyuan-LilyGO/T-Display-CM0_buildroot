#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Real LVGL widgets with an isolated backend; this never uses Bluetooth. */
#include "../src/app_ui.c"

static ble_status_t mock_status;
static ble_event_t mock_event;
static bool mock_has_event;
static unsigned int starts, stops, sends;
static uint8_t sent[BLE_MAX_PAYLOAD];
static size_t sent_size;
static unsigned char frame[1232 * 1232 * 3];
static unsigned char draw_buffer[1232 * 80 * 3];

void ble_backend_snapshot(ble_backend_t * b, ble_status_t * result) { (void)b; *result = mock_status; }
bool ble_backend_start(ble_backend_t * b) { (void)b; ++starts; mock_status.active = true; return true; }
void ble_backend_stop(ble_backend_t * b) { (void)b; ++stops; mock_status.active = mock_status.subscribed = false; }
bool ble_backend_send(ble_backend_t * b, const uint8_t * data, size_t size)
{
    (void)b;
    if(!mock_status.subscribed) return false;
    ++sends;
    memcpy(sent, data, size);
    sent_size = size;
    return true;
}
bool ble_backend_poll(ble_backend_t * b, ble_event_t * event)
{
    (void)b;
    if(!mock_has_event) return false;
    *event = mock_event;
    mock_has_event = false;
    return true;
}

static void flush(lv_display_t * display, const lv_area_t * area, uint8_t * pixels)
{
    int width = lv_display_get_horizontal_resolution(display);
    int area_width = area->x2 - area->x1 + 1;
    for(int y = area->y1; y <= area->y2; ++y)
        memcpy(frame + (y * width + area->x1) * 3,
               pixels + (y - area->y1) * area_width * 3, (size_t)area_width * 3);
    lv_display_flush_ready(display);
}

static void render(void)
{
    lv_obj_update_layout(screen);
    for(int i = 0; i < 5; ++i) { lv_tick_inc(40); lv_timer_handler(); }
}

static void capture(const char * filename, lv_display_t * display)
{
    int width = lv_display_get_horizontal_resolution(display);
    int height = lv_display_get_vertical_resolution(display);
    FILE * output = fopen(filename, "wb");
    assert(output);
    fprintf(output, "P6\n%d %d\n255\n", width, height);
    for(int i = 0; i < width * height; ++i) {
        fputc(frame[i * 3 + 2], output);
        fputc(frame[i * 3 + 1], output);
        fputc(frame[i * 3], output);
    }
    fclose(output);
}

static void check_widths(lv_obj_t * parent)
{
    lv_area_t bounds;
    lv_obj_get_content_coords(parent, &bounds);
    for(uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
        lv_obj_t * child = lv_obj_get_child(parent, (int32_t)i);
        if(lv_obj_is_hidden(child)) continue;
        lv_area_t rect;
        lv_obj_get_coords(child, &rect);
        assert(rect.x1 >= bounds.x1 && rect.x2 <= bounds.x2);
        /* Textarea text may scroll horizontally within its own viewport. */
        if(child != input) check_widths(child);
    }
}

int main(void)
{
    lv_init();
    lv_display_t * display = lv_display_create(568, 1168);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB888);
    lv_display_set_buffers(display, draw_buffer, NULL, sizeof(draw_buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    snprintf(mock_status.message, sizeof(mock_status.message), "Tap Start to make this device discoverable to your phone.");
    app_ui_create((ble_backend_t *)&mock_status);
    render();
    assert(lv_obj_has_state(send_button, LV_STATE_DISABLED));
    lv_obj_send_event(start_button, LV_EVENT_CLICKED, NULL);
    assert(starts == 1 && mock_status.active);
    assert(!lv_obj_has_state(send_button, LV_STATE_DISABLED));
    lv_textarea_set_text(input, "Hello phone");
    lv_obj_send_event(send_button, LV_EVENT_CLICKED, NULL);
    render();
    assert(sends == 0 && strstr(lv_label_get_text(notice), "6E400003"));
    assert(strstr(lv_label_get_text(send_hint), "Notify"));
    assert(strcmp(lv_textarea_get_text(input), "Hello phone") == 0);
    capture("waiting-portrait.ppm", display);
    lv_display_set_resolution(display, 1232, 504);
    render();
    check_widths(body);
    assert(!lv_obj_is_hidden(send_hint));
    lv_area_t waiting_panel, waiting_send, waiting_hint;
    lv_obj_get_content_coords(controls, &waiting_panel);
    lv_obj_get_coords(send_button, &waiting_send);
    lv_obj_get_coords(send_hint, &waiting_hint);
    assert(waiting_send.y2 <= waiting_panel.y2 && waiting_hint.y2 <= waiting_panel.y2);
    capture("waiting-landscape.ppm", display);
    lv_display_set_resolution(display, 568, 1168);
    mock_status.subscribed = true;
    snprintf(mock_status.adapter, sizeof(mock_status.adapter), "hci0");
    snprintf(mock_status.message, sizeof(mock_status.message), "Phone subscribed. Ready to send and receive.");
    render();
    assert(!lv_obj_has_state(send_button, LV_STATE_DISABLED));
    lv_textarea_set_text(input, "Hello phone");
    lv_dropdown_set_selected(line_ending, 2);
    lv_obj_send_event(send_button, LV_EVENT_CLICKED, NULL);
    assert(sends == 1 && sent_size == 13 && memcmp(sent, "Hello phone\r\n", 13) == 0);
    mock_event = (ble_event_t){ .size = 8, .data = { 'H', 'e', 'l', 'l', 'o', 0, 0xFF, '\n' } };
    mock_has_event = true;
    mock_status.rx_bytes = 8;
    mock_status.tx_bytes = 13;
    render();
    assert(history_count == 1);
    capture("portrait.ppm", display);
    const int dimensions[][2] = {
        {1232, 504}, {568, 1232}, {1232, 568}, {320, 480},
        {480, 320}, {240, 320}, {320, 240}, {568, 1168}
    };
    for(size_t i = 0; i < sizeof(dimensions) / sizeof(dimensions[0]); ++i) {
        lv_display_set_resolution(display, dimensions[i][0], dimensions[i][1]);
        render();
        check_widths(body);
        assert(strcmp(lv_textarea_get_text(input), "Hello phone") == 0 && history_count == 1);
        if(i == 0) {
            lv_area_t panel_rect, send_rect;
            lv_obj_get_content_coords(controls, &panel_rect);
            lv_obj_get_coords(send_button, &send_rect);
            assert(send_rect.y2 <= panel_rect.y2);
            capture("landscape.ppm", display);
        }
        if(i == 3) capture("compact.ppm", display);
    }
    lv_display_set_rotation(display, LV_DISPLAY_ROTATION_90);
    render();
    check_widths(body);
    lv_obj_send_event(input, LV_EVENT_CLICKED, NULL);
    render();
    assert(!lv_obj_is_hidden(keyboard));
    capture("keyboard.ppm", display);
    lv_obj_send_event(keyboard, LV_EVENT_CANCEL, NULL);
    render();
    assert(lv_obj_is_hidden(keyboard));
    lv_dropdown_set_selected(input_mode, 1);
    lv_dropdown_set_selected(line_ending, 0);
    lv_textarea_set_text(input, "00 FF 41");
    lv_obj_send_event(send_button, LV_EVENT_CLICKED, NULL);
    assert(sends == 2 && sent_size == 3 && sent[0] == 0 && sent[1] == 255 && sent[2] == 'A');
    /* Losing a subscription must preserve the draft and never submit it. */
    mock_status.subscribed = false;
    render();
    lv_obj_send_event(send_button, LV_EVENT_CLICKED, NULL);
    assert(sends == 2 && strcmp(lv_textarea_get_text(input), "00 FF 41") == 0);
    assert(strstr(lv_label_get_text(notice), "6E400003"));
    mock_status.subscribed = true;
    render();
    lv_textarea_set_text(input, "0G");
    lv_obj_send_event(send_button, LV_EVENT_CLICKED, NULL);
    render();
    assert(sends == 2 && strstr(lv_label_get_text(notice), "hex bytes"));
    for(int i = 0; i < HISTORY_COUNT + 5; ++i) { mock_has_event = true; refresh(NULL); }
    assert(history_count == HISTORY_COUNT);
    lv_dropdown_set_selected(display_mode, 1);
    lv_obj_send_event(display_mode, LV_EVENT_VALUE_CHANGED, NULL);
    assert(history_count == HISTORY_COUNT);
    clear_clicked(NULL);
    assert(history_count == 0 && mock_status.rx_bytes == 8);
    lv_obj_send_event(stop_button, LV_EVENT_CLICKED, NULL);
    assert(stops == 1 && lv_obj_has_state(send_button, LV_STATE_DISABLED));
    close_clicked(NULL);
    assert(app_ui_exit_requested());
    app_ui_destroy();
    lv_deinit();
    puts("BLE layout and action tests passed");
    return 0;
}
