#include "app_ui.h"

#include <math.h>
#include <stdbool.h>

#include <lvgl/lvgl.h>

#include "battery_status.h"

#define COLOR_BACKGROUND 0xF2F4F3
#define COLOR_SURFACE    0xFFFFFF
#define COLOR_TEXT       0x1B211F
#define COLOR_MUTED      0x66706C
#define COLOR_BORDER     0xDDE2E0
#define COLOR_ACCENT     0x198754

#define UPDATE_PERIOD_MS 2000
#define DATA_ROW_COUNT   9

static lv_obj_t * charge_values[DATA_ROW_COUNT];
static lv_obj_t * coulometer_values[DATA_ROW_COUNT];
static lv_obj_t * app_tabview;
static lv_obj_t * charge_page;
static lv_obj_t * coulometer_page;
static lv_obj_t * charge_table;
static lv_obj_t * coulometer_table;
static bool layout_wide;

static void apply_layout(bool wide)
{
    lv_obj_t * tables[2] = {charge_table, coulometer_table};
    int table_index;

    if(app_tabview == NULL) return;

    layout_wide = wide;
    lv_tabview_set_tab_bar_size(app_tabview, wide ? 48 : 60);
    lv_obj_set_style_pad_all(charge_page, wide ? 16 : 14, 0);
    lv_obj_set_style_pad_all(coulometer_page, wide ? 16 : 14, 0);

    for(table_index = 0; table_index < 2; ++table_index) {
        uint32_t row_index;
        lv_obj_t * table = tables[table_index];

        lv_obj_set_width(table, wide ? lv_pct(82) : lv_pct(100));
        for(row_index = 0; row_index < lv_obj_get_child_count(table); ++row_index) {
            lv_obj_t * row = lv_obj_get_child(table, (int32_t)row_index);
            lv_obj_set_height(row, wide ? 42 : 58);
            lv_obj_set_style_pad_hor(row, wide ? 18 : 16, 0);
        }
        lv_obj_align(table, LV_ALIGN_TOP_MID, 0, 0);
    }
}

static void screen_size_changed(lv_event_t * event)
{
    lv_obj_t * screen = lv_event_get_target_obj(event);
    bool wide = lv_obj_get_width(screen) > lv_obj_get_height(screen);

    if(wide != layout_wide) apply_layout(wide);
}

static void set_plain_container(lv_obj_t * obj)
{
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
}

static void set_double_value(lv_obj_t * label, double value,
                             double scale, const char * format)
{
    if(isnan(value)) lv_label_set_text(label, "--");
    else lv_label_set_text_fmt(label, format, value * scale);
}

static void set_integer_value(lv_obj_t * label, int value, const char * format)
{
    if(value < 0) lv_label_set_text(label, "--");
    else lv_label_set_text_fmt(label, format, value);
}

static lv_obj_t * create_data_table(lv_obj_t * parent, bool wide)
{
    lv_obj_t * table = lv_obj_create(parent);

    lv_obj_set_width(table, wide ? lv_pct(82) : lv_pct(100));
    lv_obj_set_height(table, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(table, 6, 0);
    lv_obj_set_style_bg_color(table, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(table, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(table, 1, 0);
    lv_obj_set_style_border_color(table, lv_color_hex(COLOR_BORDER), 0);
    lv_obj_set_style_pad_all(table, 0, 0);
    lv_obj_set_flex_flow(table, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(table, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(table, false);
    lv_obj_align(table, LV_ALIGN_TOP_MID, 0, 0);
    return table;
}

static void create_data_row(lv_obj_t * table, const char * name,
                            lv_obj_t ** value, bool wide, bool last)
{
    lv_obj_t * row = lv_obj_create(table);
    lv_obj_t * name_label;

    set_plain_container(row);
    lv_obj_set_size(row, lv_pct(100), wide ? 42 : 58);
    lv_obj_set_style_pad_hor(row, wide ? 18 : 16, 0);
    lv_obj_set_style_pad_ver(row, 0, 0);
    if(!last) {
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(COLOR_BORDER), 0);
    }
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    name_label = lv_label_create(row);
    lv_label_set_text(name_label, name);
    lv_obj_set_width(name_label, lv_pct(62));
    lv_label_set_long_mode(name_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(name_label, lv_color_hex(COLOR_MUTED), 0);

    *value = lv_label_create(row);
    lv_label_set_text(*value, "--");
    lv_obj_set_width(*value, lv_pct(36));
    lv_label_set_long_mode(*value, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(*value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(*value, lv_color_hex(COLOR_TEXT), 0);
}

static void create_charge_page(lv_obj_t * page, bool wide)
{
    lv_obj_t * table = create_data_table(page, wide);

    create_data_row(table, "VBUS", &charge_values[0], wide, false);
    create_data_row(table, "VSYS", &charge_values[1], wide, false);
    create_data_row(table, "VBAT", &charge_values[2], wide, false);
    create_data_row(table, "Charge current", &charge_values[3], wide, false);
    create_data_row(table, "Charge status", &charge_values[4], wide, false);
    create_data_row(table, "Precharge current limit", &charge_values[5], wide, false);
    create_data_row(table, "Fast charge current limit", &charge_values[6], wide, false);
    create_data_row(table, "Termination current limit", &charge_values[7], wide, false);
    create_data_row(table, "Charge voltage limit", &charge_values[8], wide, true);
}

static void create_coulometer_page(lv_obj_t * page, bool wide)
{
    lv_obj_t * table = create_data_table(page, wide);

    create_data_row(table, "Full charge capacity", &coulometer_values[0], wide, false);
    create_data_row(table, "Design capacity", &coulometer_values[1], wide, false);
    create_data_row(table, "Voltage", &coulometer_values[2], wide, false);
    create_data_row(table, "Current", &coulometer_values[3], wide, false);
    create_data_row(table, "Temperature", &coulometer_values[4], wide, false);
    create_data_row(table, "Remaining capacity", &coulometer_values[5], wide, false);
    create_data_row(table, "State of charge", &coulometer_values[6], wide, false);
    create_data_row(table, "State of health", &coulometer_values[7], wide, false);
    create_data_row(table, "Battery state", &coulometer_values[8], wide, true);
}

static void update_values(lv_timer_t * timer)
{
    battery_status_t status;
    LV_UNUSED(timer);

    battery_status_read(&status);

    set_double_value(charge_values[0], status.bq25896_vbus_v, 1.0, "%.3f V");
    set_double_value(charge_values[1], status.bq25896_vsys_v, 1.0, "%.3f V");
    set_double_value(charge_values[2], status.bq25896_vbat_v, 1.0, "%.3f V");
    set_double_value(charge_values[3], status.bq25896_charge_current_a,
                     1000.0, "%+.0f mA");
    lv_label_set_text(charge_values[4], status.bq25896_status);
    set_double_value(charge_values[5], status.bq25896_precharge_current_a,
                     1000.0, "%.0f mA");
    set_double_value(charge_values[6], status.bq25896_fast_charge_current_a,
                     1000.0, "%.0f mA");
    set_double_value(charge_values[7], status.bq25896_termination_current_a,
                     1000.0, "%.0f mA");
    set_double_value(charge_values[8], status.bq25896_charge_voltage_limit_v,
                     1.0, "%.3f V");

    set_integer_value(coulometer_values[0], status.bq27220_full_capacity_mah,
                      "%d mAh");
    set_integer_value(coulometer_values[1], status.bq27220_design_capacity_mah,
                      "%d mAh");
    set_double_value(coulometer_values[2], status.bq27220_voltage_v,
                     1.0, "%.3f V");
    set_double_value(coulometer_values[3], status.bq27220_current_a,
                     1000.0, "%+.0f mA");
    set_double_value(coulometer_values[4], status.bq27220_temperature_c,
                     1.0, "%.1f C");
    set_integer_value(coulometer_values[5], status.bq27220_remaining_capacity_mah,
                      "%d mAh");
    set_integer_value(coulometer_values[6], status.bq27220_soc_percent, "%d%%");
    lv_label_set_text(coulometer_values[7], status.bq27220_health);
    lv_label_set_text(coulometer_values[8], status.bq27220_status);
}

void app_ui_create(void)
{
    lv_obj_t * screen = lv_screen_active();
    bool wide = lv_obj_get_width(screen) > lv_obj_get_height(screen);
    lv_obj_t * tab_bar;
    lv_timer_t * timer;

    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_text_font(screen, &lv_font_montserrat_14, 0);
    lv_obj_set_scrollable(screen, false);

    app_tabview = lv_tabview_create(screen);
    lv_tabview_set_tab_bar_position(app_tabview, LV_DIR_TOP);
    lv_tabview_set_tab_bar_size(app_tabview, wide ? 48 : 60);
    lv_obj_set_size(app_tabview, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(app_tabview, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(app_tabview, LV_OPA_COVER, 0);

    tab_bar = lv_tabview_get_tab_bar(app_tabview);
    lv_obj_set_style_bg_color(tab_bar, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(tab_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(tab_bar, lv_color_hex(COLOR_MUTED), 0);
    lv_obj_set_style_text_color(tab_bar, lv_color_hex(COLOR_ACCENT),
                                LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_border_color(tab_bar, lv_color_hex(COLOR_ACCENT),
                                  LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_border_width(tab_bar, 3,
                                  LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_border_side(tab_bar, LV_BORDER_SIDE_BOTTOM,
                                 LV_PART_ITEMS | LV_STATE_CHECKED);

    charge_page = lv_tabview_add_tab(app_tabview, "Charge");
    coulometer_page = lv_tabview_add_tab(app_tabview, "Coulometer");

    lv_obj_set_style_pad_all(charge_page, wide ? 16 : 14, 0);
    lv_obj_set_style_pad_all(coulometer_page, wide ? 16 : 14, 0);
    lv_obj_set_style_bg_color(charge_page, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_color(coulometer_page, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_scroll_dir(charge_page, LV_DIR_VER);
    lv_obj_set_scroll_dir(coulometer_page, LV_DIR_VER);

    create_charge_page(charge_page, wide);
    create_coulometer_page(coulometer_page, wide);
    charge_table = lv_obj_get_child(charge_page, 0);
    coulometer_table = lv_obj_get_child(coulometer_page, 0);
    layout_wide = wide;
    lv_obj_add_event_cb(screen, screen_size_changed, LV_EVENT_SIZE_CHANGED, NULL);

    timer = lv_timer_create(update_values, UPDATE_PERIOD_MS, NULL);
    lv_timer_set_repeat_count(timer, -1);
    update_values(timer);
}
