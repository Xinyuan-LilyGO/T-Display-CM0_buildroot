#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Exercise the real widgets and callbacks with a backend that never touches clocks. */
#include "../src/app_ui.c"

static bool mock_available = true;
static bool mock_write_success = true;
static int write_count;
static int read_count;
static rtc_datetime_t written;
static unsigned char frame[1232 * 1232 * 3];
static unsigned char draw_buffer[1232 * 80 * 3];

const char * rtc_device_path(void) { return "/dev/rtc-test"; }

void rtc_backend_read(rtc_status_t * result)
{
    ++read_count;
    memset(result, 0, sizeof(*result));
    result->rtc_available = mock_available;
    result->system_available = true;
    result->rtc = (rtc_datetime_t){2024, 2, 29, 12, 34, 56};
    result->system_utc = (rtc_datetime_t){2024, 2, 29, 12, 34, 50};
    result->offset_seconds = 6;
    snprintf(result->system_local, sizeof(result->system_local), "2024-02-29 20:34:50 CST (+0800)");
    if(!mock_available) snprintf(result->error, sizeof(result->error), "Open RTC: No such file or directory");
}

bool rtc_backend_set(const rtc_datetime_t * value, char * error, size_t size)
{
    ++write_count;
    written = *value;
    if(!mock_write_success) snprintf(error, size, "Set RTC: permission denied");
    return mock_write_success;
}

bool rtc_backend_system_to_rtc(char * error, size_t size)
{
    return rtc_backend_set(&status.system_utc, error, size);
}

bool rtc_backend_rtc_to_system(char * error, size_t size)
{
    return rtc_backend_set(&status.rtc, error, size);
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
    for(int i = 0; i < 5; ++i) {
        lv_tick_inc(40);
        lv_timer_handler();
    }
}

static void capture(const char * filename, lv_display_t * display)
{
    int width = lv_display_get_horizontal_resolution(display);
    int height = lv_display_get_vertical_resolution(display);
    FILE * output = fopen(filename, "wb");
    assert(output != NULL);
    fprintf(output, "P6\n%d %d\n255\n", width, height);
    /* LVGL RGB888 stores the blue channel first. PPM expects red first. */
    for(int i = 0; i < width * height; ++i) {
        fputc(frame[i * 3 + 2], output);
        fputc(frame[i * 3 + 1], output);
        fputc(frame[i * 3], output);
    }
    fclose(output);
}

static lv_obj_t * find_button(lv_obj_t * parent, const char * text)
{
    if(lv_obj_check_type(parent, &lv_button_class) ||
       lv_obj_check_type(parent, &lv_msgbox_footer_button_class)) {
        lv_obj_t * child = lv_obj_get_child(parent, 0);
        if(child != NULL && lv_obj_check_type(child, &lv_label_class) &&
           strcmp(lv_label_get_text(child), text) == 0) return parent;
    }
    for(uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
        lv_obj_t * found = find_button(lv_obj_get_child(parent, (int32_t)i), text);
        if(found != NULL) return found;
    }
    return NULL;
}

static void click(lv_obj_t * parent, const char * text)
{
    lv_obj_t * target = find_button(parent, text);
    assert(target != NULL);
    lv_obj_send_event(target, LV_EVENT_CLICKED, NULL);
    render();
}

static void check_widths(lv_obj_t * parent)
{
    lv_area_t bounds;
    lv_obj_get_content_coords(parent, &bounds);
    for(uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
        lv_obj_t * child = lv_obj_get_child(parent, (int32_t)i);
        lv_area_t child_bounds;
        lv_obj_get_coords(child, &child_bounds);
        assert(child_bounds.x1 >= bounds.x1);
        assert(child_bounds.x2 <= bounds.x2);
        check_widths(child);
    }
}

int main(void)
{
    lv_init();
    lv_display_t * display = lv_display_create(568, 1232);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB888);
    lv_display_set_buffers(display, draw_buffer, NULL, sizeof(draw_buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    app_ui_create();
    render();
    assert(write_count == 0);
    assert(draft[0] == 2024 && draft[2] == 29);
    capture("portrait.ppm", display);

    /* Leap day is clamped when the year changes. User edits survive refresh and rotation. */
    click(field_boxes[0], "+");
    assert(draft[0] == 2025 && draft[2] == 28);
    const int dimensions[][2] = {
        {1232, 568}, {568, 1168}, {1168, 568}, {320, 480},
        {480, 320}, {568, 320}, {240, 320}, {320, 240}, {568, 1232}
    };
    for(size_t i = 0; i < sizeof(dimensions) / sizeof(dimensions[0]); ++i) {
        lv_display_set_resolution(display, dimensions[i][0], dimensions[i][1]);
        render();
        check_widths(body);
        assert(draft[0] == 2025 && draft[2] == 28);
        if(i == 0) capture("landscape.ppm", display);
        if(i == 3) capture("compact.ppm", display);
    }
    lv_display_set_rotation(display, LV_DISPLAY_ROTATION_90);
    render();
    check_widths(body);
    assert(draft[0] == 2025);
    lv_display_set_rotation(display, LV_DISPLAY_ROTATION_0);
    render();
    assert(write_count == 0);
    assert(read_count > 1);

    click(edit_panel, "Set RTC");
    assert(dialog != NULL && write_count == 0);
    /* Resize an open dialog, then cancel without changing any clock. */
    lv_display_set_resolution(display, 568, 320);
    render();
    assert(lv_obj_get_height(dialog) <= 320);
    click(dialog, "Cancel");
    assert(dialog == NULL && write_count == 0);
    click(edit_panel, "Set RTC");
    click(dialog, "Apply");
    assert(write_count == 1 && written.year == 2025 && written.day == 28);
    assert(strcmp(lv_label_get_text(notice), "RTC updated.") == 0);

    mock_write_success = false;
    click(clock_panel, "System to RTC");
    click(dialog, "Apply");
    assert(write_count == 2);
    assert(strstr(lv_label_get_text(notice), "permission denied") != NULL);
    mock_available = false;
    click(clock_panel, "Refresh RTC");
    assert(strcmp(lv_label_get_text(rtc_clock), "--:--:--") == 0);
    assert(lv_obj_has_state(to_system_button, LV_STATE_DISABLED));
    assert(strstr(lv_label_get_text(device_status), "No such file") != NULL);
    mock_available = true;
    click(clock_panel, "Refresh RTC");
    assert(!lv_obj_has_state(to_system_button, LV_STATE_DISABLED));
    mock_write_success = true;
    click(clock_panel, "RTC to system");
    click(dialog, "Apply");
    assert(write_count == 3);

    app_ui_create();
    render();
    assert(write_count == 3);
    lv_display_delete(display);
    assert(update_timer == NULL && screen == NULL);
    lv_deinit();
    puts("RTC layout, rotation, editing, confirmation and error tests passed; no real clocks were changed.");
    return 0;
}
