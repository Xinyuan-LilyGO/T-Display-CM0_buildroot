#include "app_ui.h"

#define COLOR_BACKGROUND 0xFFFFFF
#define COLOR_TEXT       0x171A19
#define COLOR_PLACEHOLDER 0x7B8581
#define COLOR_CURSOR     0x16875B

static void update_text_area_orientation(lv_obj_t * screen, lv_obj_t * text_area)
{
    int32_t screen_width = lv_obj_get_width(screen);
    int32_t screen_height = lv_obj_get_height(screen);

    if(screen_width < screen_height) {
        lv_obj_set_size(text_area, screen_height, screen_width);
        lv_obj_set_style_transform_pivot_x(text_area, screen_height / 2, 0);
        lv_obj_set_style_transform_pivot_y(text_area, screen_width / 2, 0);
        lv_obj_set_style_transform_angle(text_area, 2700, 0);
    }
    else {
        lv_obj_set_size(text_area, lv_pct(100), lv_pct(100));
        lv_obj_set_style_transform_angle(text_area, 0, 0);
    }

    lv_obj_align(text_area, LV_ALIGN_CENTER, 0, 0);
}

static void screen_size_changed(lv_event_t * event)
{
    lv_obj_t * screen = lv_event_get_target_obj(event);
    lv_obj_t * text_area = lv_event_get_user_data(event);

    update_text_area_orientation(screen, text_area);
}

lv_obj_t * app_ui_create(void)
{
    lv_obj_t * screen = lv_screen_active();
    lv_obj_t * text_area;

    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_scrollable(screen, false);

    text_area = lv_textarea_create(screen);
    lv_textarea_set_one_line(text_area, false);
    lv_textarea_set_placeholder_text(text_area, "Enter text...");

    lv_obj_set_style_radius(text_area, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(text_area, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(text_area, lv_color_hex(COLOR_BACKGROUND), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(text_area, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_pad_all(text_area, 24, LV_PART_MAIN);
    lv_obj_set_style_text_font(text_area, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_set_style_text_color(text_area, lv_color_hex(COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_style_text_color(text_area, lv_color_hex(COLOR_PLACEHOLDER),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_color(text_area, lv_color_hex(COLOR_CURSOR),
                                  LV_PART_CURSOR);
    lv_obj_set_style_border_width(text_area, 2, LV_PART_CURSOR);

    update_text_area_orientation(screen, text_area);
    lv_obj_add_event_cb(screen, screen_size_changed, LV_EVENT_SIZE_CHANGED, text_area);

    return text_area;
}
