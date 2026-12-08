#include <cassert>
#include <cstdio>
#include <cstring>
#include "fake_radio_hal.h"

// Use the real widgets and callbacks, backed by real RadioLib on the fake bus.
#include "../src/app_ui.c"

static uint8_t frame[1232 * 1232 * 3];
static uint8_t draw_buffer[1232 * 80 * 3];

static void flush(lv_display_t * display, const lv_area_t * area, uint8_t * pixels) {
    int width = lv_display_get_horizontal_resolution(display);
    int span = area->x2 - area->x1 + 1;
    for(int y = area->y1; y <= area->y2; ++y)
        std::memcpy(frame + (y * width + area->x1) * 3,
                    pixels + (y - area->y1) * span * 3, static_cast<size_t>(span) * 3);
    lv_display_flush_ready(display);
}

static void render() {
    for(int i = 0; i < 5; ++i) { lv_tick_inc(40); lv_timer_handler(); }
    lv_obj_update_layout(screen);
}

static void capture(const char * filename, lv_display_t * display) {
    render();
    int width = lv_display_get_horizontal_resolution(display);
    int height = lv_display_get_vertical_resolution(display);
    FILE * file = std::fopen(filename, "wb");
    assert(file);
    std::fprintf(file, "P6\n%d %d\n255\n", width, height);
    for(int i = 0; i < width * height; ++i) {
        std::fputc(frame[i * 3 + 2], file);
        std::fputc(frame[i * 3 + 1], file);
        std::fputc(frame[i * 3], file);
    }
    std::fclose(file);
}

static lora_snapshot_t snapshot() { lora_snapshot_t s; lora_backend_get_snapshot(&s); return s; }
static void click(lv_obj_t * button) { lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr); render(); }

int main() {
    lv_init();
    lv_display_t * display = lv_display_create(568, 1232);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB888);
    lv_display_set_buffers(display, draw_buffer, nullptr, sizeof(draw_buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    app_ui_create();
    render();
    assert(snapshot().configured);
    assert(lv_obj_get_x(settings_panel) == 16 && lv_obj_get_y(settings_panel) == 92);
    assert(lv_obj_get_width(settings_panel) == 536 && lv_obj_get_height(settings_panel) == 416);
    assert(lv_obj_get_x(activity_panel) == 16 && lv_obj_get_y(activity_panel) == 524);
    assert(lv_obj_get_width(activity_panel) == 536 && lv_obj_get_height(activity_panel) == 692);
    capture("portrait.ppm", display);
    lv_obj_t * original_settings = settings_panel;
    lv_display_set_resolution(display, 1232, 568);
    render();
    assert(settings_panel == original_settings); // Rotation reuses existing widgets.
    assert(lv_obj_get_width(settings_panel) == 592 && lv_obj_get_height(settings_panel) == 460);
    assert(lv_obj_get_x(activity_panel) == 624 && lv_obj_get_y(activity_panel) == 92);
    assert(lv_obj_get_width(activity_panel) == 592 && lv_obj_get_height(activity_panel) == 460);
    capture("landscape.ppm", display);
    click(send_button);
    assert(snapshot().state == LORA_STATE_SENDING);
    assert(lv_obj_has_state(apply_button, LV_STATE_DISABLED));
    assert(std::strcmp(lv_label_get_text(send_button_label), "Sending") == 0);
    click(receive_button);
    assert(snapshot().state == LORA_STATE_RECEIVING);
    click(receive_button);
    assert(snapshot().state == LORA_STATE_READY);
    lv_dropdown_set_selected(frequency_dropdown, 4);
    lv_dropdown_set_selected(bandwidth_dropdown, 0);
    click(apply_button);
    assert(snapshot().state == LORA_STATE_READY);
    assert(fake::last(0x0200) == fake::Bytes({0x02, 0x00, 0x92, 0x08, 0x08, 0x80}));
    fake::fail_init = true;
    click(apply_button);
    assert(!snapshot().configured && lv_obj_has_state(send_button, LV_STATE_DISABLED));
    assert(!lv_obj_has_state(apply_button, LV_STATE_DISABLED));
    fake::fail_init = false;
    click(apply_button);
    assert(snapshot().configured && !lv_obj_has_state(send_button, LV_STATE_DISABLED));
    app_ui_destroy();
    lv_display_delete(display);
    lv_deinit();
    assert(!fake::powered);
    puts("Portrait/landscape layout, rotation, TX/RX controls and retry UI passed.");
}
