#include "app_ui.h"

#include <stdbool.h>
#include <stdint.h>

#include <lvgl/lvgl.h>

#define COLOR_BACKGROUND  0xF3F6F5
#define COLOR_SURFACE     0xFFFFFF
#define COLOR_TEXT        0x17211D
#define COLOR_MUTED       0x68746F
#define COLOR_ACCENT      0x16875B
#define COLOR_ACCENT_DARK 0x106A47
#define COLOR_BORDER      0xDCE4E0
#define COLOR_PAUSED      0xD58B19

static int32_t counter_value;
static bool live_updates_enabled = true;
static lv_obj_t * screen;
static lv_obj_t * counter_label;
static lv_obj_t * status_label;
static lv_obj_t * status_dot;
static lv_obj_t * feedback_label;

static void set_plain_container(lv_obj_t * obj)
{
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
}

static void update_counter(void)
{
    lv_label_set_text_fmt(counter_label, "%ld", (long)counter_value);

    if(counter_value == 0) {
        lv_label_set_text(feedback_label, "Start with one small action.");
    }
    else if(counter_value > 0) {
        lv_label_set_text(feedback_label, "Progress saved for this session.");
    }
    else {
        lv_label_set_text(feedback_label, "Counter is below the starting point.");
    }
}

static void set_live_updates_view(bool update_feedback)
{
    lv_label_set_text(status_label, live_updates_enabled ? "Ready" : "Paused");
    lv_obj_set_style_bg_color(status_dot,
                              lv_color_hex(live_updates_enabled ? COLOR_ACCENT : COLOR_PAUSED),
                              0);
    if(update_feedback) {
        lv_label_set_text(feedback_label,
                          live_updates_enabled ? "Live updates enabled." :
                                                 "Live updates paused.");
    }
}

static void decrement_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    counter_value--;
    update_counter();
}

static void increment_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    counter_value++;
    update_counter();
}

static void reset_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    counter_value = 0;
    update_counter();
}

static void live_updates_changed(lv_event_t * event)
{
    lv_obj_t * sw = lv_event_get_target_obj(event);
    live_updates_enabled = lv_obj_has_state(sw, LV_STATE_CHECKED);
    set_live_updates_view(true);
}

static lv_obj_t * create_action_button(lv_obj_t * parent, const char * symbol,
                                       lv_event_cb_t callback, bool wide)
{
    lv_obj_t * button = lv_button_create(parent);
    /* Let flex sizing absorb narrow preview widths.  Fixed button widths make
     * the three controls overflow their panel on small portrait windows. */
    lv_obj_set_width(button, 0);
    lv_obj_set_height(button, wide ? 50 : 58);
    lv_obj_set_flex_grow(button, 1);
    lv_obj_set_style_radius(button, 8, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(COLOR_ACCENT), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(COLOR_ACCENT_DARK), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_border_width(button, 0, 0);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, NULL);

    lv_obj_t * label = lv_label_create(button);
    lv_label_set_text(label, symbol);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_center(label);
    return button;
}

static void create_intro(lv_obj_t * parent)
{
    lv_obj_t * intro = lv_label_create(parent);
    lv_label_set_text(intro, "A simple place to begin");
    lv_obj_set_width(intro, lv_pct(100));
    lv_obj_set_style_text_font(intro, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(intro, lv_color_hex(COLOR_TEXT), 0);

    lv_obj_t * description = lv_label_create(parent);
    lv_label_set_text(description,
                      "Use the controls below to test input and application state.");
    lv_obj_set_width(description, lv_pct(100));
    lv_label_set_long_mode(description, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(description, lv_color_hex(COLOR_MUTED), 0);
}

static lv_obj_t * create_counter_panel(lv_obj_t * parent, bool wide)
{
    lv_obj_t * counter_panel = lv_obj_create(parent);
    lv_obj_set_width(counter_panel, lv_pct(100));
    lv_obj_set_height(counter_panel, wide ? 0 : 310);
    if(wide) lv_obj_set_flex_grow(counter_panel, 1);
    lv_obj_set_style_radius(counter_panel, 8, 0);
    lv_obj_set_style_bg_color(counter_panel, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(counter_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(counter_panel, 1, 0);
    lv_obj_set_style_border_color(counter_panel, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_shadow_width(counter_panel, 0, 0);
    lv_obj_set_style_pad_all(counter_panel, wide ? 18 : 24, 0);
    lv_obj_set_style_pad_row(counter_panel, wide ? 12 : 20, 0);
    lv_obj_set_flex_flow(counter_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(counter_panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(counter_panel, false);

    lv_obj_t * counter_caption = lv_label_create(counter_panel);
    lv_label_set_text(counter_caption, "COUNTER");
    lv_obj_set_style_text_color(counter_caption, lv_color_hex(COLOR_MUTED), 0);

    counter_label = lv_label_create(counter_panel);
    lv_label_set_text(counter_label, "0");
    lv_obj_set_style_text_font(counter_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(counter_label, lv_color_hex(COLOR_TEXT), 0);

    lv_obj_t * controls = lv_obj_create(counter_panel);
    set_plain_container(controls);
    lv_obj_set_width(controls, lv_pct(100));
    lv_obj_set_height(controls, wide ? 50 : 58);
    lv_obj_set_flex_flow(controls, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(controls, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(controls, wide ? 8 : 14, 0);

    create_action_button(controls, LV_SYMBOL_MINUS, decrement_clicked, wide);

    lv_obj_t * reset = lv_button_create(controls);
    lv_obj_set_size(reset, wide ? 100 : 116, wide ? 50 : 58);
    lv_obj_set_width(reset, 0);
    lv_obj_set_flex_grow(reset, 2);
    lv_obj_set_style_radius(reset, 8, 0);
    lv_obj_set_style_bg_color(reset, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_color(reset, lv_color_hex(COLOR_BORDER), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(reset, 1, 0);
    lv_obj_set_style_border_color(reset, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_shadow_width(reset, 0, 0);
    lv_obj_add_event_cb(reset, reset_clicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t * reset_label = lv_label_create(reset);
    lv_label_set_text(reset_label, LV_SYMBOL_REFRESH "  Reset");
    lv_obj_set_style_text_color(reset_label, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_center(reset_label);

    create_action_button(controls, LV_SYMBOL_PLUS, increment_clicked, wide);

    feedback_label = lv_label_create(counter_panel);
    lv_label_set_text(feedback_label, "Start with one small action.");
    lv_obj_set_width(feedback_label, lv_pct(100));
    lv_obj_set_style_text_align(feedback_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(feedback_label, lv_color_hex(COLOR_MUTED), 0);
    return counter_panel;
}

static lv_obj_t * create_setting_row(lv_obj_t * parent)
{
    lv_obj_t * setting_row = lv_obj_create(parent);
    lv_obj_set_width(setting_row, lv_pct(100));
    lv_obj_set_height(setting_row, 72);
    lv_obj_set_style_radius(setting_row, 8, 0);
    lv_obj_set_style_bg_color(setting_row, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(setting_row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(setting_row, 1, 0);
    lv_obj_set_style_border_color(setting_row, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_pad_hor(setting_row, 18, 0);
    lv_obj_set_style_pad_ver(setting_row, 12, 0);
    lv_obj_set_flex_flow(setting_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(setting_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(setting_row, false);

    lv_obj_t * setting_text = lv_label_create(setting_row);
    lv_label_set_text(setting_text, "Live updates");
    lv_obj_set_style_text_color(setting_text, lv_color_hex(COLOR_TEXT), 0);

    lv_obj_t * live_switch = lv_switch_create(setting_row);
    lv_obj_set_size(live_switch, 52, 28);
    if(live_updates_enabled) lv_obj_add_state(live_switch, LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(live_switch, lv_color_hex(COLOR_ACCENT),
                              LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(live_switch, live_updates_changed, LV_EVENT_VALUE_CHANGED, NULL);
    return setting_row;
}

static lv_obj_t * create_info_panel(lv_obj_t * parent)
{
    lv_obj_t * panel = lv_obj_create(parent);
    lv_obj_set_width(panel, lv_pct(100));
    lv_obj_set_height(panel, 0);
    lv_obj_set_flex_grow(panel, 1);
    lv_obj_set_style_radius(panel, 8, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_shadow_width(panel, 0, 0);
    lv_obj_set_style_pad_all(panel, 18, 0);
    lv_obj_set_style_pad_row(panel, 10, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(panel, false);

    lv_obj_t * title = lv_label_create(panel);
    lv_label_set_text(title, "RESPONSIVE LAYOUT");
    lv_obj_set_style_text_color(title, lv_color_hex(COLOR_MUTED), 0);

    lv_obj_t * description = lv_label_create(panel);
    lv_label_set_text(description,
                      "Resize the window or rotate the display to switch between the "
                      "stacked and split layouts.");
    lv_obj_set_width(description, lv_pct(100));
    lv_label_set_long_mode(description, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(description, lv_color_hex(COLOR_TEXT), 0);
    return panel;
}

static void create_header(bool wide)
{
    lv_obj_t * header = lv_obj_create(screen);
    lv_obj_set_size(header, lv_pct(100), wide ? 72 : 92);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_bg_color(header, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(header, 1, 0);
    lv_obj_set_style_border_side(header, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(header, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_pad_hor(header, wide ? 18 : 24, 0);
    lv_obj_set_style_pad_ver(header, wide ? 10 : 16, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(header, false);

    lv_obj_t * title_group = lv_obj_create(header);
    set_plain_container(title_group);
    lv_obj_set_width(title_group, 0);
    lv_obj_set_height(title_group, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(title_group, 1);
    lv_obj_set_flex_flow(title_group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(title_group, 3, 0);

    lv_obj_t * title = lv_label_create(title_group);
    lv_label_set_text(title, "Template");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(COLOR_TEXT), 0);

    lv_obj_t * subtitle = lv_label_create(title_group);
    lv_label_set_text(subtitle, "LVGL application");
    lv_obj_set_style_text_color(subtitle, lv_color_hex(COLOR_MUTED), 0);

    lv_obj_t * status = lv_obj_create(header);
    lv_obj_set_size(status, 88, 34);
    lv_obj_set_style_radius(status, 8, 0);
    lv_obj_set_style_bg_color(status, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(status, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(status, 1, 0);
    lv_obj_set_style_border_color(status, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_pad_all(status, 8, 0);
    lv_obj_set_flex_flow(status, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status, 7, 0);
    lv_obj_set_scrollable(status, false);

    status_dot = lv_obj_create(status);
    lv_obj_set_size(status_dot, 9, 9);
    lv_obj_set_style_radius(status_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(status_dot,
                              lv_color_hex(live_updates_enabled ? COLOR_ACCENT : COLOR_PAUSED),
                              0);
    lv_obj_set_style_bg_opa(status_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(status_dot, 0, 0);
    lv_obj_set_style_pad_all(status_dot, 0, 0);
    lv_obj_set_scrollable(status_dot, false);

    status_label = lv_label_create(status);
    lv_label_set_text(status_label, live_updates_enabled ? "Ready" : "Paused");
    lv_obj_set_style_text_color(status_label, lv_color_hex(COLOR_TEXT), 0);
}

static void create_body(bool wide)
{
    lv_obj_t * body = lv_obj_create(screen);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_height(body, 0);
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 0, 0);
    lv_obj_set_style_radius(body, 0, 0);
    lv_obj_set_style_pad_all(body, wide ? 14 : 24, 0);
    lv_obj_set_style_pad_row(body, wide ? 14 : 20, 0);
    lv_obj_set_style_pad_column(body, 14, 0);

    if(!wide) {
        lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_scroll_dir(body, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
        create_intro(body);
        create_counter_panel(body, false);
        create_setting_row(body);
        return;
    }

    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(body, false);

    lv_obj_t * left = lv_obj_create(body);
    set_plain_container(left);
    lv_obj_set_width(left, 0);
    lv_obj_set_height(left, lv_pct(100));
    lv_obj_set_flex_grow(left, 3);
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(left, 12, 0);
    create_intro(left);
    create_counter_panel(left, true);

    lv_obj_t * right = lv_obj_create(body);
    set_plain_container(right);
    lv_obj_set_width(right, 0);
    lv_obj_set_height(right, lv_pct(100));
    lv_obj_set_flex_grow(right, 2);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(right, 14, 0);
    create_setting_row(right);
    create_info_panel(right);
}

static void render_screen(void)
{
    int32_t width = lv_obj_get_width(screen);
    int32_t height = lv_obj_get_height(screen);
    if(width <= 0 || height <= 0) return;

    /* Keep enough vertical room for the split view.  Short landscape preview
     * windows use the stacked, scrollable layout instead of clipping panels. */
    bool wide = width > height && width >= 560;

    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(screen, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(screen, false);

    create_header(wide);
    create_body(wide);
    update_counter();
    set_live_updates_view(false);
}

/* ROTATION_FIX_1：尺寸事件直接更新布局，取消宽高轮询和异步布局排队。 */
static void screen_size_changed(lv_event_t * event)
{
    if(lv_event_get_target_obj(event) != screen) return;
    render_screen();
}

void app_ui_create(void)
{
    screen = lv_screen_active();
    render_screen();
    /* ROTATION_FIX_2：公共 Wayland 后端负责唤醒刷新，不再创建启动补刷定时器。 */
    lv_obj_add_event_cb(screen, screen_size_changed, LV_EVENT_SIZE_CHANGED, NULL);
}

