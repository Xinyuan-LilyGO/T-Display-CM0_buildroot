#include "app_ui.h"
#include "rtc_backend.h"

#include <stdio.h>
#include <lvgl/lvgl.h>

#define COLOR_BG      0xF2F4F3
#define COLOR_SURFACE 0xFFFFFF
#define COLOR_TEXT    0x1B211F
#define COLOR_MUTED   0x66706C
#define COLOR_BORDER  0xDDE2E0
#define COLOR_ACCENT  0x198754
#define COLOR_SOFT    0xE2F3EC
#define COLOR_ERROR   0xB7433C
#define FIELD_COUNT 6

typedef enum { ACTION_SET, ACTION_TO_RTC, ACTION_TO_SYSTEM } action_t;

static lv_obj_t * screen;
static lv_obj_t * body;
static lv_obj_t * clock_panel;
static lv_obj_t * edit_panel;
static lv_obj_t * rtc_clock;
static lv_obj_t * rtc_date;
static lv_obj_t * device_status;
static lv_obj_t * system_clock;
static lv_obj_t * local_clock;
static lv_obj_t * offset_label;
static lv_obj_t * notice;
static lv_obj_t * field_boxes[FIELD_COUNT];
static lv_obj_t * field_values[FIELD_COUNT];
static lv_obj_t * to_system_button;
static lv_obj_t * to_rtc_button;
static lv_obj_t * dialog;
static lv_timer_t * update_timer;
static rtc_status_t status;
static int draft[FIELD_COUNT];
static rtc_datetime_t pending_value;
static action_t pending_action;

static void refresh(lv_timer_t * timer);

static void plain(lv_obj_t * object)
{
    lv_obj_set_style_bg_opa(object, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_set_style_pad_all(object, 0, 0);
    lv_obj_set_style_radius(object, 0, 0);
    lv_obj_set_style_shadow_width(object, 0, 0);
    lv_obj_set_scrollable(object, false);
}

static lv_obj_t * label(lv_obj_t * parent, const char * text, uint32_t color)
{
    lv_obj_t * object = lv_label_create(parent);
    lv_label_set_text(object, text);
    lv_obj_set_width(object, lv_pct(100));
    lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
    return object;
}

static lv_obj_t * button(lv_obj_t * parent, const char * text,
                         lv_event_cb_t callback, void * data, bool primary)
{
    lv_obj_t * object = lv_button_create(parent);
    lv_obj_set_size(object, lv_pct(100), 46);
    lv_obj_set_style_radius(object, 8, 0);
    lv_obj_set_style_shadow_width(object, 0, 0);
    lv_obj_set_style_pad_all(object, 6, 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(primary ? COLOR_ACCENT : COLOR_SOFT), 0);
    lv_obj_set_style_text_color(object, lv_color_hex(primary ? COLOR_SURFACE : COLOR_ACCENT), 0);
    lv_obj_t * text_label = lv_label_create(object);
    lv_label_set_text(text_label, text);
    lv_obj_set_width(text_label, lv_pct(100));
    lv_obj_set_style_text_align(text_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(text_label);
    if(callback != NULL) lv_obj_add_event_cb(object, callback, LV_EVENT_CLICKED, data);
    return object;
}

static lv_obj_t * panel(lv_obj_t * parent, const char * title)
{
    lv_obj_t * object = lv_obj_create(parent);
    lv_obj_set_style_bg_color(object, lv_color_hex(COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_set_style_radius(object, 12, 0);
    lv_obj_set_style_pad_all(object, 16, 0);
    lv_obj_set_style_pad_row(object, 12, 0);
    lv_obj_set_flex_flow(object, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(object, LV_DIR_VER);
    lv_obj_t * heading = label(object, title, COLOR_TEXT);
    lv_obj_set_style_text_font(heading, &lv_font_montserrat_20, 0);
    return object;
}

static void show_notice(const char * text, bool error)
{
    lv_label_set_text(notice, text);
    lv_obj_set_style_text_color(notice, lv_color_hex(error ? COLOR_ERROR : COLOR_ACCENT), 0);
}

static void update_draft_labels(void)
{
    for(int i = 0; i < FIELD_COUNT; ++i)
        lv_label_set_text_fmt(field_values[i], i == 0 ? "%04d" : "%02d", draft[i]);
}

static void load_draft(const rtc_datetime_t * value)
{
    draft[0] = value->year;
    draft[1] = value->month;
    draft[2] = value->day;
    draft[3] = value->hour;
    draft[4] = value->minute;
    draft[5] = value->second;
    update_draft_labels();
}

static void field_changed(lv_event_t * event)
{
    intptr_t code = (intptr_t)lv_event_get_user_data(event);
    int index = (int)(code / 2);
    int delta = code % 2 ? 1 : -1;
    const int minima[] = {1970, 1, 1, 0, 0, 0};
    int maxima[] = {9999, 12, rtc_days_in_month(draft[0], draft[1]), 23, 59, 59};
    if(lv_event_get_code(event) != LV_EVENT_CLICKED &&
       lv_event_get_code(event) != LV_EVENT_LONG_PRESSED_REPEAT) return;
    draft[index] += delta;
    if(draft[index] < minima[index]) draft[index] = minima[index];
    if(draft[index] > maxima[index]) draft[index] = maxima[index];
    /* Changing the month or year must never leave e.g. February 31 selected. */
    int last_day = rtc_days_in_month(draft[0], draft[1]);
    if(draft[2] > last_day) draft[2] = last_day;
    update_draft_labels();
}

static void load_system(lv_event_t * event)
{
    LV_UNUSED(event);
    refresh(NULL);
    if(!status.system_available) {
        show_notice("System time is unavailable.", true);
        return;
    }
    load_draft(&status.system_utc);
    show_notice("System UTC loaded into the editor. Press Set RTC to save.", false);
}

static void dialog_deleted(lv_event_t * event)
{
    LV_UNUSED(event);
    dialog = NULL;
}

static void cancel_action(lv_event_t * event)
{
    LV_UNUSED(event);
    if(dialog != NULL) lv_msgbox_close(dialog);
}

static void confirm_action(lv_event_t * event)
{
    char error[RTC_ERROR_SIZE] = {0};
    bool success;
    const char * message;
    LV_UNUSED(event);
    if(pending_action == ACTION_SET) {
        success = rtc_backend_set(&pending_value, error, sizeof(error));
        message = "RTC updated.";
    }
    else if(pending_action == ACTION_TO_RTC) {
        success = rtc_backend_system_to_rtc(error, sizeof(error));
        message = "System time copied to RTC.";
    }
    else {
        success = rtc_backend_rtc_to_system(error, sizeof(error));
        message = "System time updated from RTC.";
    }
    if(dialog != NULL) lv_msgbox_close(dialog);
    refresh(NULL);
    show_notice(success ? message : error, !success);
}

static void request_action(lv_event_t * event)
{
    char text[256];
    if(dialog != NULL) return;
    pending_action = (action_t)(intptr_t)lv_event_get_user_data(event);
    pending_value = (rtc_datetime_t){draft[0], draft[1], draft[2], draft[3], draft[4], draft[5]};
    if(pending_action == ACTION_SET) {
        if(!rtc_datetime_valid(&pending_value)) {
            show_notice("Select a valid UTC date and time.", true);
            return;
        }
        snprintf(text, sizeof(text), "Set the hardware clock to\n%04d-%02d-%02d %02d:%02d:%02d UTC?",
                 draft[0], draft[1], draft[2], draft[3], draft[4], draft[5]);
    }
    else if(pending_action == ACTION_TO_RTC)
        snprintf(text, sizeof(text), "Copy the current system time to the hardware clock (UTC)?");
    else
        snprintf(text, sizeof(text), "Replace system time with the current RTC time?\n"
                 "This changes the clock for all applications. Network time sync may override it.");

    dialog = lv_msgbox_create(NULL);
    lv_obj_set_width(dialog, lv_pct(90));
    lv_obj_set_style_max_width(dialog, 460, 0);
    lv_obj_set_style_max_height(dialog, lv_pct(95), 0);
    lv_obj_set_style_text_font(dialog, &lv_font_montserrat_14, 0);
    lv_obj_add_event_cb(dialog, dialog_deleted, LV_EVENT_DELETE, NULL);
    lv_msgbox_add_title(dialog, "Confirm clock change");
    lv_msgbox_add_text(dialog, text);
    lv_obj_t * cancel = lv_msgbox_add_footer_button(dialog, "Cancel");
    lv_obj_t * apply = lv_msgbox_add_footer_button(dialog, "Apply");
    lv_obj_set_height(lv_msgbox_get_footer(dialog), LV_SIZE_CONTENT);
    lv_obj_set_height(cancel, 44);
    lv_obj_set_height(apply, 44);
    lv_obj_add_event_cb(cancel, cancel_action, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(apply, confirm_action, LV_EVENT_CLICKED, NULL);
}

static void refresh_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    refresh(NULL);
    show_notice(status.rtc_available ? "RTC refreshed." : status.error, !status.rtc_available);
}

static void refresh(lv_timer_t * timer)
{
    static const char * weekdays[] = {"Sunday", "Monday", "Tuesday", "Wednesday",
                                      "Thursday", "Friday", "Saturday"};
    LV_UNUSED(timer);
    rtc_backend_read(&status);
    if(status.rtc_available) {
        lv_label_set_text_fmt(rtc_clock, "%02d:%02d:%02d", status.rtc.hour, status.rtc.minute, status.rtc.second);
        lv_label_set_text_fmt(rtc_date, "%04d-%02d-%02d  %s", status.rtc.year,
                             status.rtc.month, status.rtc.day, weekdays[rtc_datetime_weekday(&status.rtc)]);
    }
    else {
        lv_label_set_text(rtc_clock, "--:--:--");
        lv_label_set_text(rtc_date, "RTC unavailable");
    }
    lv_label_set_text(device_status, status.error[0] ? status.error : "RTC connected / updating every second");
    lv_obj_set_style_text_color(device_status, lv_color_hex(status.error[0] ? COLOR_ERROR : COLOR_ACCENT), 0);
    if(status.system_available) {
        lv_label_set_text_fmt(system_clock, "%04d-%02d-%02d  %02d:%02d:%02d UTC",
                             status.system_utc.year, status.system_utc.month, status.system_utc.day,
                             status.system_utc.hour, status.system_utc.minute, status.system_utc.second);
        lv_label_set_text(local_clock, status.system_local);
    }
    else {
        lv_label_set_text(system_clock, "--");
        lv_label_set_text(local_clock, "--");
    }
    if(status.rtc_available && status.system_available)
        lv_label_set_text_fmt(offset_label, "RTC - system: %+.0f s", (double)status.offset_seconds);
    else lv_label_set_text(offset_label, "RTC - system: --");
    lv_obj_set_state(to_system_button, LV_STATE_DISABLED, !status.rtc_available);
    lv_obj_set_state(to_rtc_button, LV_STATE_DISABLED, !status.system_available);
}

static void apply_layout(void)
{
    int32_t width = lv_obj_get_width(screen);
    int32_t height = lv_obj_get_height(screen);
    bool wide = width > height && width >= 560;
    int32_t panel_width = wide ? (width - 48) / 2 : width - 32;
    int32_t inner_width = panel_width - 32;
    int columns = inner_width < 360 ? 2 : 3;
    int32_t field_width = (inner_width - (columns - 1) * 8) / columns;
    lv_obj_set_flex_flow(body, wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(body, !wide);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_t * panels[] = {clock_panel, edit_panel};
    for(int i = 0; i < 2; ++i) {
        lv_obj_set_width(panels[i], panel_width);
        lv_obj_set_height(panels[i], wide ? lv_pct(100) : LV_SIZE_CONTENT);
        lv_obj_set_scrollable(panels[i], wide);
        lv_obj_scroll_to_y(panels[i], 0, LV_ANIM_OFF);
    }
    for(int i = 0; i < FIELD_COUNT; ++i)
        lv_obj_set_width(field_boxes[i], field_width > 0 ? field_width : 1);
    lv_obj_scroll_to_y(body, 0, LV_ANIM_OFF);
}

static void size_changed(lv_event_t * event)
{
    LV_UNUSED(event);
    apply_layout();
}

static void screen_deleted(lv_event_t * event)
{
    LV_UNUSED(event);
    if(update_timer != NULL) lv_timer_delete(update_timer);
    update_timer = NULL;
    if(dialog != NULL) lv_msgbox_close(dialog);
    screen = NULL;
}

static void create_editor(void)
{
    static const char * names[] = {"Year", "Month", "Day", "Hour", "Minute", "Second"};
    label(edit_panel, "Set the hardware clock in UTC.", COLOR_MUTED);
    lv_obj_t * fields = lv_obj_create(edit_panel);
    plain(fields);
    lv_obj_set_size(fields, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_gap(fields, 8, 0);
    lv_obj_set_flex_flow(fields, LV_FLEX_FLOW_ROW_WRAP);

    for(int i = 0; i < FIELD_COUNT; ++i) {
        field_boxes[i] = lv_obj_create(fields);
        plain(field_boxes[i]);
        lv_obj_set_height(field_boxes[i], LV_SIZE_CONTENT);
        lv_obj_set_style_pad_row(field_boxes[i], 6, 0);
        lv_obj_set_flex_flow(field_boxes[i], LV_FLEX_FLOW_COLUMN);
        label(field_boxes[i], names[i], COLOR_MUTED);
        field_values[i] = label(field_boxes[i], "--", COLOR_TEXT);
        lv_obj_set_style_text_font(field_values[i], &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_align(field_values[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t * controls = lv_obj_create(field_boxes[i]);
        plain(controls);
        lv_obj_set_size(controls, lv_pct(100), 44);
        lv_obj_set_style_pad_column(controls, 4, 0);
        lv_obj_set_flex_flow(controls, LV_FLEX_FLOW_ROW);
        for(int direction = 0; direction < 2; ++direction) {
            lv_obj_t * control = button(controls, direction ? "+" : "-", NULL, NULL, false);
            lv_obj_set_width(control, 0);
            lv_obj_set_height(control, 44);
            lv_obj_set_flex_grow(control, 1);
            lv_obj_add_event_cb(control, field_changed, LV_EVENT_ALL,
                                (void *)(intptr_t)(i * 2 + direction));
        }
    }
    button(edit_panel, "Use system UTC in editor", load_system, NULL, false);
    button(edit_panel, "Set RTC", request_action, (void *)(intptr_t)ACTION_SET, true);
    notice = label(edit_panel, "Edits are saved only after Set RTC and Apply.", COLOR_MUTED);
}

void app_ui_create(void)
{
    if(update_timer != NULL) lv_timer_delete(update_timer);
    update_timer = NULL;
    if(dialog != NULL) lv_msgbox_close(dialog);
    if(screen != NULL) {
        lv_obj_remove_event_cb(screen, size_changed);
        lv_obj_remove_event_cb(screen, screen_deleted);
    }
    screen = lv_screen_active();
    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_text_font(screen, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_pad_all(screen, 16, 0);
    lv_obj_set_style_pad_row(screen, 12, 0);
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(screen, false);

    lv_obj_t * heading = label(screen, "RTC  /  Real-time clock", COLOR_TEXT);
    lv_obj_set_style_text_font(heading, &lv_font_montserrat_20, 0);
    body = lv_obj_create(screen);
    plain(body);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_height(body, 0);
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_style_pad_gap(body, 16, 0);

    clock_panel = panel(body, "Hardware clock / UTC");
    rtc_clock = label(clock_panel, "--:--:--", COLOR_ACCENT);
    lv_obj_set_style_text_font(rtc_clock, &lv_font_montserrat_20, 0);
    rtc_date = label(clock_panel, "--", COLOR_TEXT);
    label(clock_panel, rtc_device_path(), COLOR_MUTED);
    device_status = label(clock_panel, "Reading RTC...", COLOR_MUTED);
    label(clock_panel, "System clock / UTC", COLOR_MUTED);
    system_clock = label(clock_panel, "--", COLOR_TEXT);
    label(clock_panel, "System clock / local time", COLOR_MUTED);
    local_clock = label(clock_panel, "--", COLOR_TEXT);
    offset_label = label(clock_panel, "RTC - system: --", COLOR_MUTED);
    button(clock_panel, "Refresh RTC", refresh_clicked, NULL, false);
    to_rtc_button = button(clock_panel, "System to RTC", request_action,
                           (void *)(intptr_t)ACTION_TO_RTC, false);
    to_system_button = button(clock_panel, "RTC to system", request_action,
                              (void *)(intptr_t)ACTION_TO_SYSTEM, false);

    edit_panel = panel(body, "Date & time");
    create_editor();
    refresh(NULL);
    rtc_datetime_t fallback = {2000, 1, 1, 0, 0, 0};
    load_draft(status.rtc_available ? &status.rtc :
               status.system_available ? &status.system_utc : &fallback);
    apply_layout();
    lv_obj_add_event_cb(screen, size_changed, LV_EVENT_SIZE_CHANGED, NULL);
    lv_obj_add_event_cb(screen, screen_deleted, LV_EVENT_DELETE, NULL);
    update_timer = lv_timer_create(refresh, 1000, NULL);
}
