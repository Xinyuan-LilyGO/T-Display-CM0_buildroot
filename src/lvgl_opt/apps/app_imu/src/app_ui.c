#include "app_ui.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include <lvgl/lvgl.h>

#include "imu_iio.h"

#define COLOR_BACKGROUND  0xF2F5F4
#define COLOR_SURFACE     0xFFFFFF
#define COLOR_TEXT        0x17201C
#define COLOR_MUTED       0x65716C
#define COLOR_BORDER      0xD9E1DD
#define COLOR_ACCENT      0x087A69
#define COLOR_ACCENT_DARK 0x055E51
#define COLOR_SKY         0x5D9FC6
#define COLOR_GROUND      0xB7844A
#define COLOR_WARNING     0xC67A13
#define COLOR_AXIS_X      0xD9534F
#define COLOR_AXIS_Y      0x2F9D67
#define COLOR_AXIS_Z      0x3979C3

#define UPDATE_PERIOD_MS 100
#define GRAVITY_MPS2 9.80665
#define DEGREES_PER_RADIAN 57.29577951308232

typedef struct {
    lv_obj_t * row;
    lv_obj_t * value;
    lv_obj_t * bar;
} axis_view_t;

static axis_view_t accel_views[3];
static axis_view_t gyro_views[3];
static lv_obj_t * app_screen;
static lv_obj_t * header_container;
static lv_obj_t * body_container;
static lv_obj_t * left_column;
static lv_obj_t * right_column;
static lv_obj_t * attitude_panel;
static lv_obj_t * attitude_indicator;
static lv_obj_t * attitude_metrics;
static lv_obj_t * sensor_panels[2];
static lv_obj_t * chart_panel;
static lv_obj_t * status_pill;
static lv_obj_t * status_dot;
static lv_obj_t * status_label;
static lv_obj_t * source_label;
static lv_obj_t * roll_label;
static lv_obj_t * pitch_label;
static lv_obj_t * magnitude_label;
static lv_obj_t * attitude_ground;
static lv_obj_t * horizon_line;
static lv_obj_t * pause_label;
static lv_obj_t * calibration_label;
static lv_obj_t * motion_chart;
static lv_chart_series_t * motion_series;
static lv_timer_t * sample_timer;

static imu_iio_sample_t last_sample;
static bool last_sample_valid;
static bool demo_mode;
static bool paused;
static double zero_roll;
static double zero_pitch;
static double gyro_bias[3];
static unsigned int read_failures;

static double clamp_double(double value, double minimum, double maximum)
{
    if(value < minimum) return minimum;
    if(value > maximum) return maximum;
    return value;
}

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

static lv_obj_t * create_panel_heading(lv_obj_t * parent, const char * title,
                                       const char * hint)
{
    lv_obj_t * row = lv_obj_create(parent);
    set_plain_container(row);
    lv_obj_set_size(row, lv_pct(100), 22);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t * title_label = lv_label_create(row);
    lv_label_set_text(title_label, title);
    lv_obj_set_style_text_color(title_label, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_text_font(title_label, &lv_font_montserrat_14, 0);

    if(hint != NULL) {
        lv_obj_t * hint_label = lv_label_create(row);
        lv_label_set_text(hint_label, hint);
        lv_obj_set_style_text_color(hint_label, lv_color_hex(COLOR_MUTED), 0);
    }
    return row;
}

static void set_status(const char * text, uint32_t color, uint32_t background)
{
    lv_label_set_text(status_label, text);
    lv_obj_set_style_bg_color(status_dot, lv_color_hex(color), 0);
    lv_obj_set_style_bg_color(status_pill, lv_color_hex(background), 0);
}

static void make_demo_sample(imu_iio_sample_t * sample)
{
    double seconds = (double)lv_tick_get() / 1000.0;
    double pitch = 18.0 * sin(seconds * 0.72);
    double roll = 29.0 * sin(seconds * 0.43 + 0.6);
    double pitch_radians = pitch / DEGREES_PER_RADIAN;
    double roll_radians = roll / DEGREES_PER_RADIAN;

    sample->accel_x = -GRAVITY_MPS2 * sin(pitch_radians);
    sample->accel_y = GRAVITY_MPS2 * sin(roll_radians) * cos(pitch_radians);
    sample->accel_z = GRAVITY_MPS2 * cos(roll_radians) * cos(pitch_radians);
    sample->gyro_x = (29.0 * 0.43 * cos(seconds * 0.43 + 0.6)) /
                     DEGREES_PER_RADIAN;
    sample->gyro_y = (18.0 * 0.72 * cos(seconds * 0.72)) /
                     DEGREES_PER_RADIAN;
    sample->gyro_z = 0.12 * sin(seconds * 0.31);
    sample->has_accel = 1;
    sample->has_gyro = 1;
}

static void calculate_attitude(const imu_iio_sample_t * sample,
                               double * roll, double * pitch, double * magnitude)
{
    *magnitude = sqrt(sample->accel_x * sample->accel_x +
                      sample->accel_y * sample->accel_y +
                      sample->accel_z * sample->accel_z);
    *roll = atan2(sample->accel_y, sample->accel_z) * DEGREES_PER_RADIAN;
    *pitch = atan2(-sample->accel_x,
                   sqrt(sample->accel_y * sample->accel_y +
                        sample->accel_z * sample->accel_z)) * DEGREES_PER_RADIAN;
}

static void update_axis_view(axis_view_t * view, double value, double scale,
                             const char * unit)
{
    int32_t bar_value = (int32_t)lround(value * scale);
    lv_label_set_text_fmt(view->value, "%+.2f %s", value, unit);
    lv_bar_set_value(view->bar, bar_value, LV_ANIM_OFF);
}

static void set_axis_unavailable(axis_view_t views[3])
{
    int i;
    for(i = 0; i < 3; ++i) {
        lv_label_set_text(views[i].value, "--");
        lv_bar_set_value(views[i].bar, 0, LV_ANIM_OFF);
    }
}

static void update_attitude_view(double roll, double pitch, double magnitude)
{
    int32_t horizon_y = (int32_t)lround(clamp_double(pitch, -45.0, 45.0));
    int32_t rotation = (int32_t)lround(-clamp_double(roll, -90.0, 90.0) * 10.0);

    lv_label_set_text_fmt(roll_label, "%+.1f deg", roll);
    lv_label_set_text_fmt(pitch_label, "%+.1f deg", pitch);
    lv_label_set_text_fmt(magnitude_label, "%.2f m/s2", magnitude);

    lv_obj_align(attitude_ground, LV_ALIGN_CENTER, 0, 110 + horizon_y);
    lv_obj_align(horizon_line, LV_ALIGN_CENTER, 0, horizon_y);
    lv_obj_set_style_transform_rotation(horizon_line, rotation, 0);
}

static void update_sample_view(const imu_iio_sample_t * sample)
{
    double roll = 0.0;
    double pitch = 0.0;
    double magnitude = 0.0;

    if(sample->has_accel) {
        calculate_attitude(sample, &roll, &pitch, &magnitude);
        roll -= zero_roll;
        pitch -= zero_pitch;
        update_attitude_view(roll, pitch, magnitude);
        update_axis_view(&accel_views[0], sample->accel_x, 100.0, "m/s2");
        update_axis_view(&accel_views[1], sample->accel_y, 100.0, "m/s2");
        update_axis_view(&accel_views[2], sample->accel_z, 100.0, "m/s2");
        lv_chart_set_next_value(motion_chart, motion_series,
                                (int32_t)lround(magnitude * 100.0));
    }
    else {
        set_axis_unavailable(accel_views);
        lv_label_set_text(roll_label, "--");
        lv_label_set_text(pitch_label, "--");
        lv_label_set_text(magnitude_label, "No accelerometer");
    }

    if(sample->has_gyro) {
        update_axis_view(&gyro_views[0], sample->gyro_x - gyro_bias[0], 100.0, "rad/s");
        update_axis_view(&gyro_views[1], sample->gyro_y - gyro_bias[1], 100.0, "rad/s");
        update_axis_view(&gyro_views[2], sample->gyro_z - gyro_bias[2], 100.0, "rad/s");
    }
    else {
        set_axis_unavailable(gyro_views);
    }
}

static void sample_timer_cb(lv_timer_t * timer)
{
    imu_iio_sample_t sample;
    LV_UNUSED(timer);

    if(paused) return;

    if(demo_mode) {
        make_demo_sample(&sample);
    }
    else if(imu_iio_read(&sample) != 0) {
        read_failures++;
        if(read_failures < 3) return;
        demo_mode = true;
        set_status("DEMO", COLOR_WARNING, 0xFFF4DE);
        lv_label_set_text(source_label, "IIO read failed - synthetic preview");
        make_demo_sample(&sample);
    }
    else {
        read_failures = 0;
    }

    last_sample = sample;
    last_sample_valid = true;
    update_sample_view(&sample);
}

static void connect_sensor(void)
{
    const char * path;

    read_failures = 0;
    last_sample_valid = false;
    zero_roll = 0.0;
    zero_pitch = 0.0;
    gyro_bias[0] = 0.0;
    gyro_bias[1] = 0.0;
    gyro_bias[2] = 0.0;

    if(imu_iio_init(NULL) == 0) {
        demo_mode = false;
        path = imu_iio_device_path();
        set_status("LIVE", COLOR_ACCENT, 0xE3F4EF);
        lv_label_set_text_fmt(source_label, "Linux IIO - %s", path ? path : "connected");
    }
    else {
        demo_mode = true;
        set_status("DEMO", COLOR_WARNING, 0xFFF4DE);
        lv_label_set_text(source_label, "No IIO device - synthetic preview");
    }

    if(paused) {
        set_status("PAUSED", COLOR_MUTED, 0xE9EEEC);
        lv_label_set_text(calibration_label, "Connected - updates paused");
        return;
    }

    lv_label_set_text(calibration_label, "Ready for calibration");
    sample_timer_cb(sample_timer);
}

static void refresh_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    connect_sensor();
}

static void calibrate_clicked(lv_event_t * event)
{
    double magnitude;
    LV_UNUSED(event);

    if(!last_sample_valid) return;

    if(last_sample.has_accel) {
        calculate_attitude(&last_sample, &zero_roll, &zero_pitch, &magnitude);
    }
    if(last_sample.has_gyro) {
        gyro_bias[0] = last_sample.gyro_x;
        gyro_bias[1] = last_sample.gyro_y;
        gyro_bias[2] = last_sample.gyro_z;
    }

    lv_label_set_text(calibration_label, "Reference captured");
    update_sample_view(&last_sample);
}

static void pause_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    paused = !paused;

    if(paused) {
        lv_label_set_text(pause_label, LV_SYMBOL_PLAY "  Resume");
        set_status("PAUSED", COLOR_MUTED, 0xE9EEEC);
        lv_label_set_text(calibration_label, "Updates paused");
    }
    else {
        lv_label_set_text(pause_label, LV_SYMBOL_PAUSE "  Pause");
        set_status(demo_mode ? "DEMO" : "LIVE",
                   demo_mode ? COLOR_WARNING : COLOR_ACCENT,
                   demo_mode ? 0xFFF4DE : 0xE3F4EF);
        lv_label_set_text(calibration_label, "Updates resumed");
        sample_timer_cb(sample_timer);
    }
}

static lv_obj_t * create_button(lv_obj_t * parent, const char * text,
                                lv_event_cb_t callback, bool primary,
                                lv_obj_t ** text_label)
{
    lv_obj_t * button = lv_button_create(parent);
    lv_obj_set_height(button, 52);
    lv_obj_set_width(button, lv_pct(49));
    lv_obj_set_style_radius(button, 8, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_border_width(button, primary ? 0 : 1, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_bg_color(button,
                              lv_color_hex(primary ? COLOR_ACCENT : COLOR_SURFACE), 0);
    lv_obj_set_style_bg_color(button,
                              lv_color_hex(primary ? COLOR_ACCENT_DARK : COLOR_BACKGROUND),
                              LV_STATE_PRESSED);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, NULL);

    *text_label = lv_label_create(button);
    lv_label_set_text(*text_label, text);
    lv_obj_set_style_text_color(*text_label,
                                primary ? lv_color_white() : lv_color_hex(COLOR_TEXT), 0);
    lv_obj_center(*text_label);
    return button;
}

static void create_axis_row(lv_obj_t * parent, const char * name,
                            uint32_t color, int32_t bar_range, axis_view_t * view,
                            bool wide)
{
    lv_obj_t * row = lv_obj_create(parent);
    view->row = row;
    set_plain_container(row);
    lv_obj_set_size(row, lv_pct(100), wide ? 23 : 34);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, wide ? 8 : 12, 0);

    lv_obj_t * axis = lv_label_create(row);
    lv_label_set_text(axis, name);
    lv_obj_set_width(axis, 16);
    lv_obj_set_style_text_color(axis, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(axis, &lv_font_montserrat_14, 0);

    view->bar = lv_bar_create(row);
    lv_obj_set_size(view->bar, 0, 8);
    lv_obj_set_flex_grow(view->bar, 1);
    lv_bar_set_range(view->bar, -bar_range, bar_range);
    lv_bar_set_value(view->bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_radius(view->bar, 4, LV_PART_MAIN);
    lv_obj_set_style_radius(view->bar, 4, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(view->bar, lv_color_hex(0xE9EEEC), LV_PART_MAIN);
    lv_obj_set_style_bg_color(view->bar, lv_color_hex(color), LV_PART_INDICATOR);

    view->value = lv_label_create(row);
    lv_label_set_text(view->value, "--");
    lv_obj_set_width(view->value, wide ? 116 : 126);
    lv_obj_set_style_text_align(view->value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(view->value, lv_color_hex(COLOR_TEXT), 0);
}

static lv_obj_t * create_sensor_panel(lv_obj_t * parent, const char * title,
                                      const char * unit_hint, axis_view_t views[3],
                                      int32_t bar_range, bool wide)
{
    static const char * axis_names[3] = {"X", "Y", "Z"};
    static const uint32_t axis_colors[3] = {COLOR_AXIS_X, COLOR_AXIS_Y, COLOR_AXIS_Z};
    lv_obj_t * panel = lv_obj_create(parent);
    int i;

    style_panel(panel, wide ? 10 : 14);
    lv_obj_set_width(panel, lv_pct(100));
    lv_obj_set_height(panel, wide ? 124 : 166);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, wide ? 2 : 6, 0);
    create_panel_heading(panel, title, unit_hint);

    for(i = 0; i < 3; ++i) {
        create_axis_row(panel, axis_names[i], axis_colors[i], bar_range,
                        &views[i], wide);
    }
    return panel;
}

static lv_obj_t * create_attitude_panel(lv_obj_t * parent, bool wide)
{
    lv_obj_t * panel = lv_obj_create(parent);
    lv_obj_t * content;
    lv_obj_t * attitude;
    lv_obj_t * center_mark;
    lv_obj_t * metrics;
    lv_obj_t * caption;

    style_panel(panel, wide ? 14 : 18);
    attitude_panel = panel;
    lv_obj_set_width(panel, lv_pct(100));
    if(wide) {
        lv_obj_set_height(panel, 0);
        lv_obj_set_flex_grow(panel, 1);
    }
    else {
        lv_obj_set_height(panel, 286);
    }
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 10, 0);
    create_panel_heading(panel, "ATTITUDE", "gravity reference");

    content = lv_obj_create(panel);
    set_plain_container(content);
    lv_obj_set_width(content, lv_pct(100));
    lv_obj_set_height(content, 0);
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(content, LV_FLEX_ALIGN_SPACE_EVENLY,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    attitude = lv_obj_create(content);
    attitude_indicator = attitude;
    lv_obj_set_size(attitude, wide ? 170 : 178, wide ? 170 : 178);
    lv_obj_set_style_radius(attitude, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(attitude, lv_color_hex(COLOR_SKY), 0);
    lv_obj_set_style_bg_opa(attitude, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(attitude, 4, 0);
    lv_obj_set_style_border_color(attitude, lv_color_hex(0xE7ECEA), 0);
    lv_obj_set_style_pad_all(attitude, 0, 0);
    lv_obj_set_scrollable(attitude, false);

    attitude_ground = lv_obj_create(attitude);
    lv_obj_set_size(attitude_ground, 250, 220);
    lv_obj_set_style_bg_color(attitude_ground, lv_color_hex(COLOR_GROUND), 0);
    lv_obj_set_style_bg_opa(attitude_ground, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(attitude_ground, 0, 0);
    lv_obj_set_style_radius(attitude_ground, 0, 0);
    lv_obj_set_scrollable(attitude_ground, false);

    horizon_line = lv_obj_create(attitude);
    lv_obj_set_size(horizon_line, 142, 3);
    lv_obj_set_style_bg_color(horizon_line, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(horizon_line, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(horizon_line, 0, 0);
    lv_obj_set_style_radius(horizon_line, 2, 0);
    lv_obj_set_scrollable(horizon_line, false);

    center_mark = lv_obj_create(attitude);
    lv_obj_set_size(center_mark, 12, 12);
    lv_obj_set_style_radius(center_mark, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(center_mark, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_bg_opa(center_mark, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(center_mark, 3, 0);
    lv_obj_set_style_border_color(center_mark, lv_color_white(), 0);
    lv_obj_set_style_pad_all(center_mark, 0, 0);
    lv_obj_center(center_mark);
    lv_obj_set_scrollable(center_mark, false);

    metrics = lv_obj_create(content);
    attitude_metrics = metrics;
    set_plain_container(metrics);
    lv_obj_set_width(metrics, wide ? 190 : 210);
    lv_obj_set_height(metrics, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(metrics, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(metrics, 8, 0);

    caption = lv_label_create(metrics);
    lv_label_set_text(caption, "ROLL");
    lv_obj_set_style_text_color(caption, lv_color_hex(COLOR_MUTED), 0);
    roll_label = lv_label_create(metrics);
    lv_label_set_text(roll_label, "--");
    lv_obj_set_style_text_font(roll_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(roll_label, lv_color_hex(COLOR_TEXT), 0);

    caption = lv_label_create(metrics);
    lv_label_set_text(caption, "PITCH");
    lv_obj_set_style_text_color(caption, lv_color_hex(COLOR_MUTED), 0);
    pitch_label = lv_label_create(metrics);
    lv_label_set_text(pitch_label, "--");
    lv_obj_set_style_text_font(pitch_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(pitch_label, lv_color_hex(COLOR_TEXT), 0);

    magnitude_label = lv_label_create(metrics);
    lv_label_set_text(magnitude_label, "--");
    lv_obj_set_style_text_color(magnitude_label, lv_color_hex(COLOR_ACCENT), 0);

    source_label = lv_label_create(panel);
    lv_label_set_text(source_label, "Connecting to Linux IIO...");
    lv_obj_set_width(source_label, lv_pct(100));
    lv_label_set_long_mode(source_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(source_label, lv_color_hex(COLOR_MUTED), 0);

    update_attitude_view(0.0, 0.0, 0.0);
    return panel;
}

static lv_obj_t * create_controls(lv_obj_t * parent)
{
    lv_obj_t * controls = lv_obj_create(parent);
    lv_obj_t * unused_label;

    set_plain_container(controls);
    lv_obj_set_size(controls, lv_pct(100), 64);
    lv_obj_set_flex_flow(controls, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(controls, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    create_button(controls, LV_SYMBOL_SETTINGS "  Calibrate", calibrate_clicked,
                  false, &unused_label);
    create_button(controls, LV_SYMBOL_PAUSE "  Pause", pause_clicked,
                  true, &pause_label);
    return controls;
}

static lv_obj_t * create_chart_panel(lv_obj_t * parent, bool wide)
{
    lv_obj_t * panel = lv_obj_create(parent);
    chart_panel = panel;

    style_panel(panel, wide ? 10 : 14);
    lv_obj_set_width(panel, lv_pct(100));
    if(wide) {
        lv_obj_set_height(panel, 0);
        lv_obj_set_flex_grow(panel, 1);
    }
    else {
        lv_obj_set_height(panel, 190);
    }
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 7, 0);
    create_panel_heading(panel, "MOTION HISTORY", "accel magnitude");

    motion_chart = lv_chart_create(panel);
    lv_obj_set_width(motion_chart, lv_pct(100));
    lv_obj_set_height(motion_chart, 0);
    lv_obj_set_flex_grow(motion_chart, 1);
    lv_chart_set_type(motion_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(motion_chart, 36);
    lv_chart_set_update_mode(motion_chart, LV_CHART_UPDATE_MODE_SHIFT);
    lv_chart_set_axis_range(motion_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 2000);
    lv_chart_set_div_line_count(motion_chart, 3, 6);
    lv_obj_set_style_bg_opa(motion_chart, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(motion_chart, 0, 0);
    lv_obj_set_style_line_color(motion_chart, lv_color_hex(0xE1E7E4), LV_PART_MAIN);
    lv_obj_set_style_line_width(motion_chart, 1, LV_PART_MAIN);
    lv_obj_set_style_line_width(motion_chart, 3, LV_PART_ITEMS);
    lv_obj_set_style_width(motion_chart, 0, LV_PART_INDICATOR);
    lv_obj_set_style_height(motion_chart, 0, LV_PART_INDICATOR);
    motion_series = lv_chart_add_series(motion_chart, lv_color_hex(COLOR_ACCENT),
                                        LV_CHART_AXIS_PRIMARY_Y);
    return panel;
}

static void create_header(lv_obj_t * screen, bool wide)
{
    lv_obj_t * header = lv_obj_create(screen);
    lv_obj_t * title_group;
    lv_obj_t * title;
    lv_obj_t * subtitle;
    lv_obj_t * refresh;
    lv_obj_t * refresh_icon;

    header_container = header;

    lv_obj_set_size(header, lv_pct(100), wide ? 76 : 92);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_bg_color(header, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(header, 1, 0);
    lv_obj_set_style_border_side(header, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(header, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_pad_hor(header, wide ? 18 : 22, 0);
    lv_obj_set_style_pad_ver(header, wide ? 10 : 16, 0);
    lv_obj_set_style_pad_column(header, 10, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(header, false);

    title_group = lv_obj_create(header);
    set_plain_container(title_group);
    lv_obj_set_width(title_group, 0);
    lv_obj_set_height(title_group, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(title_group, 1);
    lv_obj_set_flex_flow(title_group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(title_group, 2, 0);

    title = lv_label_create(title_group);
    lv_label_set_text(title, "Motion");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(COLOR_TEXT), 0);

    subtitle = lv_label_create(title_group);
    lv_label_set_text(subtitle, "IMU live monitor");
    lv_obj_set_style_text_color(subtitle, lv_color_hex(COLOR_MUTED), 0);

    status_pill = lv_obj_create(header);
    lv_obj_set_size(status_pill, 82, 34);
    lv_obj_set_style_radius(status_pill, 8, 0);
    lv_obj_set_style_border_width(status_pill, 0, 0);
    lv_obj_set_style_pad_all(status_pill, 8, 0);
    lv_obj_set_flex_flow(status_pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status_pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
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
    lv_obj_add_event_cb(refresh, refresh_clicked, LV_EVENT_CLICKED, NULL);

    refresh_icon = lv_label_create(refresh);
    lv_label_set_text(refresh_icon, LV_SYMBOL_REFRESH);
    lv_obj_set_style_text_color(refresh_icon, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_center(refresh_icon);
}

static void apply_layout(bool wide)
{
    axis_view_t * view_groups[2] = {accel_views, gyro_views};
    int group;
    int axis;

    lv_obj_set_size(header_container, lv_pct(100), wide ? 76 : 92);
    lv_obj_set_style_pad_hor(header_container, wide ? 18 : 22, 0);
    lv_obj_set_style_pad_ver(header_container, wide ? 10 : 16, 0);

    lv_obj_set_style_pad_all(body_container, wide ? 14 : 18, 0);
    lv_obj_set_style_pad_row(body_container, wide ? 14 : 16, 0);
    lv_obj_set_style_pad_column(body_container, wide ? 14 : 16, 0);
    lv_obj_set_flex_flow(body_container,
                         wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(body_container, wide ? LV_DIR_NONE : LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body_container,
                              wide ? LV_SCROLLBAR_MODE_OFF : LV_SCROLLBAR_MODE_AUTO);

    lv_obj_set_flex_grow(left_column, 0);
    lv_obj_set_width(left_column, wide ? lv_pct(42) : lv_pct(100));
    lv_obj_set_height(left_column, wide ? lv_pct(100) : LV_SIZE_CONTENT);

    lv_obj_set_width(right_column, wide ? 0 : lv_pct(100));
    lv_obj_set_flex_grow(right_column, wide ? 1 : 0);
    lv_obj_set_height(right_column, wide ? lv_pct(100) : LV_SIZE_CONTENT);

    lv_obj_set_style_pad_all(attitude_panel, wide ? 14 : 18, 0);
    lv_obj_set_height(attitude_panel, wide ? 0 : 286);
    lv_obj_set_flex_grow(attitude_panel, wide ? 1 : 0);
    lv_obj_set_size(attitude_indicator, wide ? 170 : 178, wide ? 170 : 178);
    lv_obj_set_width(attitude_metrics, wide ? 190 : 210);

    for(group = 0; group < 2; ++group) {
        lv_obj_set_style_pad_all(sensor_panels[group], wide ? 10 : 14, 0);
        lv_obj_set_height(sensor_panels[group], wide ? 124 : 166);
        lv_obj_set_style_pad_row(sensor_panels[group], wide ? 2 : 6, 0);

        for(axis = 0; axis < 3; ++axis) {
            lv_obj_set_height(view_groups[group][axis].row, wide ? 23 : 34);
            lv_obj_set_style_pad_column(view_groups[group][axis].row,
                                        wide ? 8 : 12, 0);
            lv_obj_set_width(view_groups[group][axis].value, wide ? 116 : 126);
        }
    }

    lv_obj_set_style_pad_all(chart_panel, wide ? 10 : 14, 0);
    lv_obj_set_height(chart_panel, wide ? 0 : 190);
    lv_obj_set_flex_grow(chart_panel, wide ? 1 : 0);

    lv_obj_update_layout(app_screen);
    if(wide) lv_obj_scroll_to(body_container, 0, 0, LV_ANIM_OFF);
}

static void screen_size_changed(lv_event_t * event)
{
    lv_obj_t * screen = (lv_obj_t *)lv_event_get_current_target(event);
    bool wide = lv_obj_get_width(screen) > lv_obj_get_height(screen);

    apply_layout(wide);
}

void app_ui_create(void)
{
    lv_obj_t * screen = lv_screen_active();
    bool wide = lv_obj_get_width(screen) > lv_obj_get_height(screen);

    app_screen = screen;

    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_text_font(screen, &lv_font_montserrat_14, 0);
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(screen, false);

    create_header(screen, wide);

    body_container = lv_obj_create(screen);
    set_plain_container(body_container);
    lv_obj_set_width(body_container, lv_pct(100));
    lv_obj_set_height(body_container, 0);
    lv_obj_set_flex_grow(body_container, 1);
    lv_obj_set_style_pad_all(body_container, wide ? 14 : 18, 0);
    lv_obj_set_style_pad_row(body_container, wide ? 14 : 16, 0);
    lv_obj_set_style_pad_column(body_container, wide ? 14 : 16, 0);
    lv_obj_set_flex_flow(body_container,
                         wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(body_container, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_scroll_dir(body_container, wide ? LV_DIR_NONE : LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body_container,
                              wide ? LV_SCROLLBAR_MODE_OFF : LV_SCROLLBAR_MODE_AUTO);

    left_column = lv_obj_create(body_container);
    set_plain_container(left_column);
    lv_obj_set_width(left_column, wide ? lv_pct(42) : lv_pct(100));
    lv_obj_set_height(left_column, wide ? lv_pct(100) : LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(left_column, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(left_column, 12, 0);

    create_attitude_panel(left_column, wide);
    create_controls(left_column);
    calibration_label = lv_label_create(left_column);
    lv_label_set_text(calibration_label, "Ready for calibration");
    lv_obj_set_width(calibration_label, lv_pct(100));
    lv_obj_set_style_text_align(calibration_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(calibration_label, lv_color_hex(COLOR_MUTED), 0);

    right_column = lv_obj_create(body_container);
    set_plain_container(right_column);
    lv_obj_set_width(right_column, wide ? 0 : lv_pct(100));
    if(wide) lv_obj_set_flex_grow(right_column, 1);
    lv_obj_set_height(right_column, wide ? lv_pct(100) : LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(right_column, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(right_column, 12, 0);

    sensor_panels[0] = create_sensor_panel(right_column, "ACCELEROMETER", "m/s2",
                                           accel_views, 2000, wide);
    sensor_panels[1] = create_sensor_panel(right_column, "GYROSCOPE", "rad/s",
                                           gyro_views, 1000, wide);
    create_chart_panel(right_column, wide);
    apply_layout(wide);

    lv_obj_add_event_cb(screen, screen_size_changed, LV_EVENT_SIZE_CHANGED, NULL);

    sample_timer = lv_timer_create(sample_timer_cb, UPDATE_PERIOD_MS, NULL);
    lv_timer_set_repeat_count(sample_timer, -1);
    connect_sensor();
}
