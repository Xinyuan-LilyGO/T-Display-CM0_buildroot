#include "map_touch.h"
#include "app_ui.h"
#include <lvgl/lvgl.h>

#if LV_USE_WAYLAND
/* This LVGL exposes no public seat/surface accessor. Read its matching header;
 * do not replace its touch listener, input callback, or shared driver source. */
#include <src/drivers/wayland/lv_wayland_private.h>
#include <math.h>
#include <string.h>

static struct wl_touch * map_touch;
static struct wl_seat * map_seat;
static lv_indev_t * suspended_input;
static lv_indev_t * cancelled_input;
static struct {
    int32_t id;
    int x, y;
    bool used;
} contacts[10];
static unsigned contact_count, excess_contacts;
static bool rejected, finishing;
static double start_distance;

static void resume_cancelled_input(void) {
    if(!cancelled_input) return;
    lv_indev_reset(cancelled_input, NULL);
    lv_indev_enable(cancelled_input, true);
    cancelled_input = NULL;
}

static lv_point_t map_position(wl_fixed_t x, wl_fixed_t y) {
    lv_point_t p = {wl_fixed_to_int(x), wl_fixed_to_int(y)};
    lv_display_rotate_point(lv_display_get_default(), &p);
    return p;
}

static void resume_input(void) {
    if(!suspended_input) return;
    lv_indev_reset(suspended_input, NULL);
    lv_indev_wait_release(suspended_input);
    lv_indev_enable(suspended_input, true);
    suspended_input = NULL;
}
static void cancel_sequence(void) {
    app_ui_map_pinch_end(false);
    memset(contacts, 0, sizeof(contacts));
    contact_count = excess_contacts = 0;
    rejected = finishing = false;
    resume_input();
}
static int find_contact(int32_t id) {
    for(unsigned i = 0; i < 10; ++i) if(contacts[i].used && contacts[i].id == id) return (int)i;
    return -1;
}
static double contact_distance(void) {
    int first = -1;
    for(unsigned i = 0; i < 10; ++i) if(contacts[i].used) {
        if(first < 0) first = (int)i;
        else return hypot((double)contacts[i].x - contacts[first].x, (double)contacts[i].y - contacts[first].y);
    }
    return 0;
}
static void map_down(void * data, struct wl_touch * touch, uint32_t serial, uint32_t time,
                     struct wl_surface * surface, int32_t id, wl_fixed_t x, wl_fixed_t y) {
    (void)data; (void)touch; (void)serial; (void)time;
    /* Some older drivers ignore wl_touch.cancel, leaving their last point
     * pressed. Resume at the next fresh down, after native input has new data. */
    resume_cancelled_input();
    if(find_contact(id) >= 0) return;
    if(contact_count == 0 && excess_contacts == 0) rejected = finishing = false;
    unsigned slot = 0;
    while(slot < 10 && contacts[slot].used) ++slot;
    if(slot == 10) { ++excess_contacts; rejected = true; app_ui_map_pinch_end(false); return; }
    contacts[slot].used = true; contacts[slot].id = id;
    lv_point_t point = map_position(x, y);
    contacts[slot].x = point.x; contacts[slot].y = point.y;
    ++contact_count;
    lv_display_t * display = lv_display_get_default();
    lv_wl_window_t * window = display ? lv_display_get_driver_data(display) : NULL;
    if(!window || surface != window->body ||
       !app_ui_map_touch_allowed(contacts[slot].x, contacts[slot].y)) rejected = true;
    if(contact_count > 2 || finishing) rejected = true;
    if(rejected) { if(suspended_input) app_ui_map_pinch_end(false); return; }
    if(contact_count != 2) return;
    /* Both fingers must still be inside the map, away from its controls. */
    for(unsigned i = 0; i < 10; ++i) if(contacts[i].used &&
        !app_ui_map_touch_allowed(contacts[i].x, contacts[i].y)) { rejected = true; return; }
    start_distance = contact_distance();
    lv_indev_t * input = lv_wayland_get_touchscreen(display);
    if(start_distance < 16 || !input || !app_ui_map_pinch_begin()) { rejected = true; return; }
    suspended_input = input;
    /* Only an accepted two-finger map gesture temporarily owns this input. */
    lv_indev_enable(input, false);
    lv_indev_reset(input, NULL);
}
static void map_motion(void * data, struct wl_touch * touch, uint32_t time, int32_t id,
                       wl_fixed_t x, wl_fixed_t y) {
    (void)data; (void)touch; (void)time;
    int slot = find_contact(id);
    if(slot < 0) return;
    lv_point_t point = map_position(x, y);
    contacts[slot].x = point.x; contacts[slot].y = point.y;
}
static void map_frame(void * data, struct wl_touch * touch) {
    (void)data; (void)touch;
    if(suspended_input && !rejected && !finishing && app_ui_map_pinch_active())
        app_ui_map_pinch_update(contact_distance() / start_distance);
}
static void map_up(void * data, struct wl_touch * touch, uint32_t serial, uint32_t time, int32_t id) {
    (void)data; (void)touch; (void)serial; (void)time;
    int slot = find_contact(id);
    if(slot >= 0) {
        /* Apply the last pair of positions even if up precedes the final frame. */
        if(suspended_input && contact_count == 2 && !rejected && !finishing)
            app_ui_map_pinch_update(contact_distance() / start_distance);
        contacts[slot].used = false; --contact_count;
    } else if(excess_contacts) --excess_contacts;
    else return;
    if(suspended_input) finishing = true;
    if(contact_count || excess_contacts) return;
    if(suspended_input) app_ui_map_pinch_end(!rejected);
    resume_input();
    rejected = finishing = false;
}
static void map_cancel(void * data, struct wl_touch * touch) {
    (void)data; (void)touch;
    if(suspended_input) { cancelled_input = suspended_input; suspended_input = NULL; }
    cancel_sequence();
}
static const struct wl_touch_listener map_listener = {
    .down = map_down, .up = map_up, .motion = map_motion,
    .frame = map_frame, .cancel = map_cancel
};

void map_touch_destroy(void) {
    cancel_sequence();
    resume_cancelled_input();
    if(map_touch) wl_touch_destroy(map_touch);
    map_touch = NULL; map_seat = NULL;
}
void map_touch_poll(void) {
    if(map_touch && (map_seat != lv_wl_ctx.seat.wl_seat || !lv_wl_ctx.seat.touch)) map_touch_destroy();
    if(suspended_input && !app_ui_map_pinch_active()) {
        rejected = true;
        app_ui_map_pinch_end(false);
    }
    if(map_touch || !lv_wl_ctx.wl_display || !lv_wl_ctx.seat.wl_seat || !lv_wl_ctx.seat.touch) return;
    map_seat = lv_wl_ctx.seat.wl_seat;
    /* A second protocol object receives the same surface touch events. LVGL's
     * native single-touch object and callbacks remain intact on every page. */
    map_touch = wl_seat_get_touch(map_seat);
    if(map_touch) wl_touch_add_listener(map_touch, &map_listener, NULL);
}
#else
void map_touch_poll(void) {}
void map_touch_destroy(void) {}
#endif
