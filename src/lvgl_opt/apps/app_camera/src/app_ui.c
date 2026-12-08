#include "app_ui.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <lvgl/lvgl.h>

#include "camera_libcamera.h"

#define COLOR_BLACK       0x050607
#define COLOR_PANEL       0x101214
#define COLOR_WHITE       0xF7F8F8
#define COLOR_MUTED       0xA8ADB0
#define COLOR_ACCENT      0xE7B84B
#define COLOR_LIVE        0x4FD39A
#define COLOR_ERROR       0xF07467
#define COLOR_LINE        0xFFFFFF

#define FRAME_PERIOD_MS 66
#define RECONNECT_PERIOD_MS 2000

static camera_libcamera_t * camera;
static lv_obj_t * screen;
static lv_obj_t * preview_canvas;
static lv_obj_t * empty_state;
static lv_obj_t * empty_title;
static lv_obj_t * empty_detail;
static lv_obj_t * header;
static lv_obj_t * title_label;
static lv_obj_t * status_dot;
static lv_obj_t * status_label;
static lv_obj_t * retry_button;
static lv_obj_t * controls;
static lv_obj_t * mode_label;
static lv_obj_t * resolution_label;
static lv_obj_t * shutter_button;
static lv_obj_t * focus_button;
static lv_obj_t * focus_slider;
static lv_obj_t * focus_value_label;
static lv_obj_t * toast;
static lv_obj_t * toast_label;
static lv_obj_t * flash_overlay;
static lv_obj_t * grid_lines[4];
static lv_timer_t * frame_timer;
static lv_timer_t * toast_timer;
static lv_timer_t * flash_timer;

static uint32_t * preview_buffer;
static uint32_t preview_width;
static uint32_t preview_height;
static uint32_t reconnect_tick;
static uint32_t last_frame_tick;
static unsigned int read_failures;
static bool online;
static bool capture_pending;

#define FOCUS_SLIDER_MAX 1000

static void set_plain_object(lv_obj_t * object)
{
    lv_obj_set_style_bg_opa(object, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_set_style_radius(object, 0, 0);
    lv_obj_set_style_pad_all(object, 0, 0);
    lv_obj_set_scrollable(object, false);
}

static void show_toast(const char * text)
{
    lv_label_set_text(toast_label, text);
    lv_obj_set_hidden(toast, false);
    lv_timer_reset(toast_timer);
    lv_timer_resume(toast_timer);
}

static void toast_timer_cb(lv_timer_t * timer)
{
    lv_obj_set_hidden(toast, true);
    lv_timer_pause(timer);
}

static void flash_timer_cb(lv_timer_t * timer)
{
    lv_obj_set_hidden(flash_overlay, true);
    lv_timer_pause(timer);
}

static void set_online_state(bool is_online)
{
    online = is_online;
    lv_obj_set_style_bg_color(status_dot,
                              lv_color_hex(is_online ? COLOR_LIVE : COLOR_ERROR), 0);
    lv_label_set_text(status_label, is_online ? "LIVE" : "OFFLINE");

    if(is_online) {
        lv_label_set_text_fmt(resolution_label, "%s  %lu x %lu",
                              camera_libcamera_has_autofocus(camera) ? "AF" : "FIXED",
                              (unsigned long)camera_libcamera_width(camera),
                              (unsigned long)camera_libcamera_height(camera));
        lv_obj_set_hidden(empty_state, true);
        for(int i = 0; i < 4; ++i) lv_obj_set_hidden(grid_lines[i], false);
        if(camera_libcamera_has_autofocus(camera))
            lv_obj_set_hidden(focus_button, false);
        else
            lv_obj_set_hidden(focus_button, true);
        if(camera_libcamera_has_manual_focus(camera)) {
            lv_obj_set_hidden(focus_slider, false);
            lv_obj_set_hidden(focus_value_label, false);
            lv_label_set_text(focus_value_label, "MF --");
        }
        else {
            lv_obj_set_hidden(focus_slider, true);
            lv_obj_set_hidden(focus_value_label, true);
        }
    }
    else {
        lv_label_set_text(resolution_label, "LIBCAMERA");
        lv_obj_set_hidden(empty_state, false);
        for(int i = 0; i < 4; ++i) lv_obj_set_hidden(grid_lines[i], true);
        lv_obj_set_hidden(focus_button, true);
        lv_obj_set_hidden(focus_slider, true);
        lv_obj_set_hidden(focus_value_label, true);
    }
}

static void connect_camera(void)
{
    const char * preferred = getenv("LIBCAMERA_CAMERA_ID");
    reconnect_tick = lv_tick_get();
    read_failures = 0;

    if(camera_libcamera_open(camera, preferred) == 0) {
        set_online_state(true);
        last_frame_tick = lv_tick_get();
        return;
    }

    set_online_state(false);
    lv_label_set_text(empty_title, "Camera unavailable");
    lv_label_set_text(empty_detail, "Waiting for libcamera");
}

static void retry_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    connect_camera();
    if(!online) show_toast("No camera detected");
}

static void focus_clicked(lv_event_t * event)
{
    int result;
    LV_UNUSED(event);
    if(!online || !camera_libcamera_has_autofocus(camera)) return;

    result = camera_libcamera_trigger_focus(camera);
    if(result == 0) {
        show_toast("AF requested");
    }
    else if(result > 0) show_toast("Continuous AF active");
    else {
        show_toast("Autofocus unavailable");
    }
}

static void focus_slider_changed(lv_event_t * event)
{
    lv_obj_t * slider = lv_event_get_target_obj(event);
    const int32_t value = lv_slider_get_value(slider);
    const float minimum = camera_libcamera_focus_min(camera);
    const float maximum = camera_libcamera_focus_max(camera);
    const float position = minimum +
                           (maximum - minimum) *
                           (float)value / (float)FOCUS_SLIDER_MAX;

    if(!online || !camera_libcamera_has_manual_focus(camera)) return;
    if(camera_libcamera_set_focus_position(camera, position) == 0) {
        lv_label_set_text_fmt(focus_value_label, "MF %.1f", (double)position);
    }
}

static void shutter_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    if(!online) {
        show_toast("Camera is not ready");
        return;
    }

    capture_pending = true;
    lv_obj_set_hidden(flash_overlay, false);
    lv_timer_reset(flash_timer);
    lv_timer_resume(flash_timer);
}

static void frame_timer_cb(lv_timer_t * timer)
{
    camera_frame_t frame;
    int result;
    LV_UNUSED(timer);

    if(!online) {
        if(lv_tick_elaps(reconnect_tick) >= RECONNECT_PERIOD_MS) connect_camera();
        return;
    }

    result = camera_libcamera_read(camera, &frame);
    if(result == 0) {
        if(lv_tick_elaps(last_frame_tick) < 3000) return;
        camera_libcamera_close(camera);
        set_online_state(false);
        lv_label_set_text(empty_title, "Camera stopped");
        lv_label_set_text(empty_detail, "Restarting libcamera");
        reconnect_tick = lv_tick_get();
        return;
    }
    if(result < 0) {
        if(++read_failures < 3) return;
        camera_libcamera_close(camera);
        set_online_state(false);
        lv_label_set_text(empty_title, "Camera disconnected");
        lv_label_set_text(empty_detail, "Reconnecting automatically");
        reconnect_tick = lv_tick_get();
        return;
    }

    read_failures = 0;
    last_frame_tick = lv_tick_get();
    camera_frame_render_xrgb8888(&frame, preview_buffer,
                                  preview_width, preview_height);
    lv_obj_invalidate(preview_canvas);

    if(capture_pending) {
        char saved_path[512];
        capture_pending = false;
        if(camera_frame_save_bmp(&frame, saved_path, sizeof(saved_path)) == 0) {
            show_toast("Photo saved to Pictures/Camera");
        }
        else {
            show_toast("Could not save photo");
        }
    }
}

static lv_obj_t * create_icon_button(lv_obj_t * parent, const char * symbol,
                                     lv_event_cb_t callback)
{
    lv_obj_t * button = lv_button_create(parent);
    lv_obj_set_size(button, 54, 54);
    lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x25282A), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x3B3F42), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(0x5A5F62), 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, NULL);

    lv_obj_t * label = lv_label_create(button);
    lv_label_set_text(label, symbol);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(COLOR_WHITE), 0);
    lv_obj_center(label);
    return button;
}

static void resize_preview(uint32_t width, uint32_t height)
{
    uint32_t * resized;
    size_t pixel_count;

    if(width == 0 || height == 0 ||
       (width == preview_width && height == preview_height)) return;
    if(width > 4096 || height > 4096) return;

    pixel_count = (size_t)width * height;
    resized = realloc(preview_buffer, pixel_count * sizeof(uint32_t));
    if(resized == NULL) {
        show_toast("Not enough memory for preview");
        return;
    }

    preview_buffer = resized;
    preview_width = width;
    preview_height = height;
    lv_canvas_set_buffer(preview_canvas, preview_buffer,
                         (int32_t)preview_width, (int32_t)preview_height,
                         LV_COLOR_FORMAT_XRGB8888);
    lv_canvas_fill_bg(preview_canvas, lv_color_hex(COLOR_BLACK), LV_OPA_COVER);
}

static void layout_grid(uint32_t width, uint32_t height)
{
    lv_obj_set_size(grid_lines[0], 1, (int32_t)height);
    lv_obj_set_pos(grid_lines[0], (int32_t)(width / 3), 0);
    lv_obj_set_size(grid_lines[1], 1, (int32_t)height);
    lv_obj_set_pos(grid_lines[1], (int32_t)(width * 2 / 3), 0);
    lv_obj_set_size(grid_lines[2], (int32_t)width, 1);
    lv_obj_set_pos(grid_lines[2], 0, (int32_t)(height / 3));
    lv_obj_set_size(grid_lines[3], (int32_t)width, 1);
    lv_obj_set_pos(grid_lines[3], 0, (int32_t)(height * 2 / 3));
}

static void layout_ui(void)
{
    int32_t width = lv_obj_get_width(screen);
    int32_t height = lv_obj_get_height(screen);
    bool landscape = width > height;
    int32_t control_size = landscape ? (width < 720 ? 176 : 190) :
                           (height < 600 ? 154 : 188);
    int32_t view_width = landscape ? width - control_size : width;
    int32_t view_height = landscape ? height : height - control_size;

    if(view_width < 1 || view_height < 1) return;
    resize_preview((uint32_t)view_width, (uint32_t)view_height);
    lv_obj_set_pos(preview_canvas, 0, 0);
    lv_obj_set_size(preview_canvas, view_width, view_height);

    lv_obj_set_pos(header, 0, 0);
    lv_obj_set_size(header, view_width, 72);
    lv_obj_set_pos(status_dot, 18, 29);
    lv_obj_set_pos(status_label, 34, 26);
    lv_obj_set_pos(resolution_label, 18, 47);
    lv_obj_align_to(title_label, header, LV_ALIGN_TOP_MID, 0, 24);
    lv_obj_set_pos(retry_button, view_width - 60, 9);
    lv_obj_set_hidden(title_label, view_width < 420);

    lv_obj_set_pos(empty_state, 0, 0);
    lv_obj_set_size(empty_state, view_width, view_height);
    lv_obj_center(empty_title);
    lv_obj_align_to(empty_title, empty_state, LV_ALIGN_CENTER, 0, -8);
    lv_obj_align_to(empty_detail, empty_title, LV_ALIGN_OUT_BOTTOM_MID, 0, 8);
    layout_grid((uint32_t)view_width, (uint32_t)view_height);

    if(landscape) {
        /* Use the full left column, with 100 px above and 40 px below. */
        int32_t slider_height = height - 140;
        if(slider_height < 40) slider_height = 40;
        lv_obj_set_pos(controls, view_width, 0);
        lv_obj_set_size(controls, control_size, height);
        lv_obj_align_to(mode_label, controls, LV_ALIGN_TOP_MID, 0, 32);
        lv_obj_set_size(shutter_button, 82, 82);
        lv_obj_align(shutter_button, LV_ALIGN_RIGHT_MID, -16, 0);
        lv_obj_align_to(focus_button, shutter_button, LV_ALIGN_OUT_BOTTOM_MID, 0, 24);
        lv_slider_set_orientation(focus_slider, LV_SLIDER_ORIENTATION_VERTICAL);
        lv_obj_set_size(focus_slider, 28, slider_height);
        /* Reset the portrait TOP_MID anchor before placing the left column. */
        lv_obj_align(focus_slider, LV_ALIGN_TOP_LEFT, control_size - 144, 100);
        lv_obj_set_style_bg_opa(focus_slider, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(focus_slider, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(focus_slider, LV_OPA_COVER, LV_PART_KNOB);
        lv_obj_set_ext_click_area(focus_slider, 8);
        lv_obj_align_to(focus_value_label, focus_slider, LV_ALIGN_OUT_TOP_MID, 0, -10);
        lv_obj_set_size(flash_overlay, view_width, view_height);
        lv_obj_set_pos(flash_overlay, 0, 0);
        lv_obj_align_to(toast, controls, LV_ALIGN_OUT_LEFT_MID, -16, 0);
    }
    else {
        lv_obj_set_pos(controls, 0, view_height);
        lv_obj_set_size(controls, width, control_size);
        lv_obj_align_to(mode_label, controls, LV_ALIGN_TOP_MID, 0, 18);
        lv_obj_set_size(shutter_button, control_size < 170 ? 76 : 86,
                        control_size < 170 ? 76 : 86);
        lv_obj_align_to(shutter_button, controls, LV_ALIGN_BOTTOM_MID, 0,
                        control_size < 170 ? -15 : -22);
        lv_obj_align_to(focus_button, controls, LV_ALIGN_BOTTOM_LEFT, 28,
                        control_size < 170 ? -28 : -36);
        lv_slider_set_orientation(focus_slider, LV_SLIDER_ORIENTATION_HORIZONTAL);
        lv_obj_set_size(focus_slider, width - 40, 20);
        lv_obj_set_ext_click_area(focus_slider, 0);
        lv_obj_align(focus_slider, LV_ALIGN_TOP_MID, 0, 60);
        lv_obj_align(focus_value_label, LV_ALIGN_TOP_MID, 0, 40);
        lv_obj_set_size(flash_overlay, width, view_height);
        lv_obj_set_pos(flash_overlay, 0, 0);
        lv_obj_align_to(toast, controls, LV_ALIGN_OUT_TOP_MID, 0, -14);
    }

}

static void screen_size_changed(lv_event_t * event)
{
    LV_UNUSED(event);
    layout_ui();
}

void app_ui_create(void)
{
    screen = lv_screen_active();
    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BLACK), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_scrollable(screen, false);

    camera = camera_libcamera_create();

    preview_canvas = lv_canvas_create(screen);

    empty_state = lv_obj_create(screen);
    set_plain_object(empty_state);
    lv_obj_set_style_bg_color(empty_state, lv_color_hex(0x15191B), 0);
    lv_obj_set_style_bg_opa(empty_state, LV_OPA_COVER, 0);
    lv_obj_set_clickable(empty_state, false);

    empty_title = lv_label_create(empty_state);
    lv_label_set_text(empty_title, "Opening camera");
    lv_obj_set_style_text_font(empty_title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(empty_title, lv_color_hex(COLOR_WHITE), 0);

    empty_detail = lv_label_create(empty_state);
    lv_label_set_text(empty_detail, "Starting libcamera");
    lv_obj_set_style_text_color(empty_detail, lv_color_hex(COLOR_MUTED), 0);

    for(int i = 0; i < 4; ++i) {
        grid_lines[i] = lv_obj_create(screen);
        set_plain_object(grid_lines[i]);
        lv_obj_set_style_bg_color(grid_lines[i], lv_color_hex(COLOR_LINE), 0);
        lv_obj_set_style_bg_opa(grid_lines[i], LV_OPA_20, 0);
        lv_obj_set_clickable(grid_lines[i], false);
    }

    header = lv_obj_create(screen);
    set_plain_object(header);
    lv_obj_set_style_bg_color(header, lv_color_hex(COLOR_BLACK), 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_50, 0);

    status_dot = lv_obj_create(header);
    lv_obj_set_size(status_dot, 9, 9);
    lv_obj_set_style_radius(status_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(status_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(status_dot, 0, 0);
    lv_obj_set_style_pad_all(status_dot, 0, 0);
    lv_obj_set_scrollable(status_dot, false);

    status_label = lv_label_create(header);
    lv_label_set_text(status_label, "OFFLINE");
    lv_obj_set_style_text_font(status_label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(status_label, lv_color_hex(COLOR_WHITE), 0);

    resolution_label = lv_label_create(header);
    lv_label_set_text(resolution_label, "LIBCAMERA");
    lv_obj_set_style_text_font(resolution_label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(resolution_label, lv_color_hex(COLOR_MUTED), 0);

    title_label = lv_label_create(header);
    lv_label_set_text(title_label, "CAMERA");
    lv_obj_set_style_text_font(title_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(title_label, lv_color_hex(COLOR_WHITE), 0);

    retry_button = create_icon_button(header, LV_SYMBOL_REFRESH, retry_clicked);
    lv_obj_set_size(retry_button, 48, 48);
    lv_obj_set_style_bg_opa(retry_button, LV_OPA_50, 0);

    flash_overlay = lv_obj_create(screen);
    lv_obj_set_style_bg_color(flash_overlay, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(flash_overlay, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(flash_overlay, 0, 0);
    lv_obj_set_style_radius(flash_overlay, 0, 0);
    lv_obj_set_style_pad_all(flash_overlay, 0, 0);
    lv_obj_set_clickable(flash_overlay, false);
    lv_obj_set_hidden(flash_overlay, true);

    controls = lv_obj_create(screen);
    lv_obj_set_style_bg_color(controls, lv_color_hex(COLOR_PANEL), 0);
    lv_obj_set_style_bg_opa(controls, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(controls, 0, 0);
    lv_obj_set_style_radius(controls, 0, 0);
    lv_obj_set_style_pad_all(controls, 0, 0);
    lv_obj_set_scrollable(controls, false);

    mode_label = lv_label_create(controls);
    lv_label_set_text(mode_label, "PHOTO");
    lv_obj_set_style_text_font(mode_label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(mode_label, lv_color_hex(COLOR_ACCENT), 0);

    shutter_button = lv_button_create(controls);
    lv_obj_set_style_radius(shutter_button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(shutter_button, lv_color_hex(COLOR_WHITE), 0);
    lv_obj_set_style_bg_color(shutter_button, lv_color_hex(0xCDD1D2), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(shutter_button, 5, 0);
    lv_obj_set_style_border_color(shutter_button, lv_color_hex(0x5B6063), 0);
    lv_obj_set_style_shadow_width(shutter_button, 0, 0);
    lv_obj_add_event_cb(shutter_button, shutter_clicked, LV_EVENT_CLICKED, NULL);

    focus_button = create_icon_button(controls, LV_SYMBOL_EYE_OPEN, focus_clicked);
    lv_obj_set_hidden(focus_button, true);

    focus_slider = lv_slider_create(controls);
    lv_slider_set_range(focus_slider, 0, FOCUS_SLIDER_MAX);
    lv_slider_set_value(focus_slider, FOCUS_SLIDER_MAX / 2, LV_ANIM_OFF);
    lv_obj_set_height(focus_slider, 20);
    lv_obj_set_style_bg_color(focus_slider, lv_color_hex(0x303538), LV_PART_MAIN);
    lv_obj_set_style_bg_color(focus_slider, lv_color_hex(COLOR_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(focus_slider, lv_color_hex(COLOR_WHITE), LV_PART_KNOB);
    lv_obj_set_style_width(focus_slider, 16, LV_PART_KNOB);
    lv_obj_set_style_height(focus_slider, 16, LV_PART_KNOB);
    lv_obj_add_event_cb(focus_slider, focus_slider_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_set_hidden(focus_slider, true);

    focus_value_label = lv_label_create(controls);
    lv_label_set_text(focus_value_label, "MF");
    lv_obj_set_style_text_font(focus_value_label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(focus_value_label, lv_color_hex(COLOR_ACCENT), 0);
    lv_obj_set_hidden(focus_value_label, true);

    toast = lv_obj_create(screen);
    lv_obj_set_size(toast, LV_SIZE_CONTENT, 42);
    lv_obj_set_style_radius(toast, 6, 0);
    lv_obj_set_style_bg_color(toast, lv_color_hex(0x202325), 0);
    lv_obj_set_style_bg_opa(toast, LV_OPA_90, 0);
    lv_obj_set_style_border_width(toast, 1, 0);
    lv_obj_set_style_border_color(toast, lv_color_hex(0x555A5D), 0);
    lv_obj_set_style_pad_hor(toast, 14, 0);
    lv_obj_set_style_pad_ver(toast, 11, 0);
    lv_obj_set_scrollable(toast, false);
    lv_obj_set_hidden(toast, true);

    toast_label = lv_label_create(toast);
    lv_label_set_text(toast_label, "");
    lv_obj_set_style_text_color(toast_label, lv_color_hex(COLOR_WHITE), 0);
    lv_obj_center(toast_label);

    toast_timer = lv_timer_create(toast_timer_cb, 2200, NULL);
    lv_timer_pause(toast_timer);
    flash_timer = lv_timer_create(flash_timer_cb, 100, NULL);
    lv_timer_pause(flash_timer);
    frame_timer = lv_timer_create(frame_timer_cb, FRAME_PERIOD_MS, NULL);

    layout_ui();
    set_online_state(false);
    connect_camera();
    lv_obj_add_event_cb(screen, screen_size_changed, LV_EVENT_SIZE_CHANGED, NULL);
}
