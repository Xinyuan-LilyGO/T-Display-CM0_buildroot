#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <lvgl/lvgl.h>
#undef LV_USE_WAYLAND
#define LV_USE_WAYLAND 1
#undef LV_WAYLAND_WINDOW_H
#include <lvgl/drivers/wayland/lv_wayland_window.h>
#include "../../../lv_port_linux/lvgl/src/drivers/wayland/lv_wayland_keyboard.c"

lv_wl_ctx_t lv_wl_ctx;
void lv_wayland_update_indevs(lv_indev_read_cb_t cb, void * data) {
    for(lv_indev_t * d=lv_indev_get_next(NULL);d;d=lv_indev_get_next(d))
        if(lv_indev_get_read_cb(d)==cb) lv_indev_set_driver_data(d,data);
}
void lv_wayland_indevs_ready(lv_indev_read_cb_t cb) { (void)cb; }
static unsigned clicks;
static void clicked(lv_event_t * e) { (void)e; ++clicks; }
static void key_event(lv_wl_seat_keyboard_t * k, uint32_t code, xkb_keysym_t sym, bool pressed) {
    k->xkb_state->symbol=sym;
    keyboard_handle_key(NULL,k->wl_keyboard,0,0,code,pressed ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
}
static void tap(lv_wl_seat_keyboard_t * k, xkb_keysym_t sym) {
    key_event(k,30,sym,true); key_event(k,30,sym,false);
}
int main(void) {
    lv_init();
    lv_display_t * display=lv_display_create(568,1168);
    struct wl_seat seat={0};
    lv_wl_seat_keyboard_t * k=lv_wayland_seat_keyboard_create(&seat);
    struct xkb_state xkb={0}; k->xkb_state=&xkb;
    lv_wl_ctx.seat.keyboard=k;
    lv_indev_t * indev=lv_wayland_keyboard_create();
    lv_group_t * group=lv_group_create(); lv_indev_set_group(indev,group);
    lv_obj_t * textarea=lv_textarea_create(lv_screen_active()); lv_textarea_set_text(textarea,"");
    lv_obj_t * button=lv_button_create(lv_screen_active()); lv_obj_add_event_cb(button,clicked,LV_EVENT_CLICKED,NULL);
    lv_group_add_obj(group,textarea); lv_group_add_obj(group,button);
    /* All edges arrive before LVGL reads, as in one Wayland dispatch. */
    tap(k,'A'); tap(k,'b'); tap(k,'1'); tap(k,'!'); tap(k,XKB_KEY_KP_Decimal); tap(k,XKB_KEY_KP_9);
    lv_indev_read(indev); assert(!strcmp(lv_textarea_get_text(textarea),"Ab1!.9"));
    tap(k,XKB_KEY_Left); tap(k,XKB_KEY_BackSpace); tap(k,XKB_KEY_Delete);
    lv_indev_read(indev); assert(!strcmp(lv_textarea_get_text(textarea),"Ab1!"));
    tap(k,0xe9); tap(k,0x01004e2d); lv_indev_read(indev);
    assert(!strcmp(lv_textarea_get_text(textarea),"Ab1!\xc3\xa9\xe4\xb8\xad"));
    tap(k,XKB_KEY_Tab); lv_indev_read(indev); assert(lv_group_get_focused(group)==button);
    tap(k,XKB_KEY_Return); lv_indev_read(indev); assert(clicks==1);
    tap(k,XKB_KEY_ISO_Left_Tab); lv_indev_read(indev); assert(lv_group_get_focused(group)==textarea);
    lv_textarea_set_text(textarea,"");
    /* Rollover and Shift released before the letter. No lost second key. */
    key_event(k,30,'X',true); key_event(k,31,'y',true);
    key_event(k,30,'x',false); key_event(k,31,'y',false); lv_indev_read(indev);
    assert(!strcmp(lv_textarea_get_text(textarea),"Xy") && k->state==LV_INDEV_STATE_RELEASED);
    key_event(k,30,'Z',true); key_event(k,30,'z',false); lv_indev_read(indev);
    assert(!strcmp(lv_textarea_get_text(textarea),"XyZ"));
    xkb.ctrl=true; tap(k,'c'); xkb.ctrl=false;
    xkb.alt=true; tap(k,'x'); xkb.alt=false;
    lv_indev_read(indev); assert(!strcmp(lv_textarea_get_text(textarea),"XyZ"));
    /* LVGL still repeats held keys; losing focus stops repeat, not a click. */
    key_event(k,30,'a',true); lv_indev_read(indev);
    lv_tick_inc(500); lv_indev_read(indev); lv_tick_inc(100); lv_indev_read(indev);
    assert(strlen(lv_textarea_get_text(textarea))>4);
    keyboard_handle_leave(NULL,k->wl_keyboard,0,NULL); size_t length=strlen(lv_textarea_get_text(textarea));
    lv_tick_inc(1000); lv_indev_read(indev); assert(strlen(lv_textarea_get_text(textarea))==length);
    keyboard_handle_enter(NULL,k->wl_keyboard,0,NULL,NULL);
    tap(k,'b'); lv_indev_read(indev); assert(strlen(lv_textarea_get_text(textarea))==length+1);
    lv_group_focus_obj(button); key_event(k,30,XKB_KEY_Return,true); lv_indev_read(indev);
    keyboard_handle_leave(NULL,k->wl_keyboard,0,NULL); lv_indev_read(indev);
    assert(clicks==1 && !lv_obj_has_state(button,LV_STATE_PRESSED));
    /* Oversized bursts stay bounded and end released. */
    lv_group_focus_obj(textarea);
    for(unsigned i=0;i<300;++i) tap(k,'q');
    lv_indev_read(indev); assert(!k->queue_count && k->state==LV_INDEV_STATE_RELEASED);
    lv_group_focus_obj(button); key_event(k,30,XKB_KEY_Return,true); lv_indev_read(indev);
    lv_wayland_seat_keyboard_delete(k); lv_indev_read(indev);
    assert(clicks==1 && !lv_obj_has_state(button,LV_STATE_PRESSED));
    /* Replug rebinds the existing LVGL indev/group without recreating the UI. */
    k=lv_wayland_seat_keyboard_create(&seat); k->xkb_state=&xkb;
    tap(k,XKB_KEY_Return); lv_indev_read(indev); assert(clicks==2);
    lv_wayland_seat_keyboard_delete(k); lv_indev_delete(indev); lv_group_delete(group);
    lv_display_delete(display); lv_deinit();
    puts("Wayland keyboard bursts, rollover, editing, Unicode, Shift+Tab, repeat, focus loss and hotplug passed");
}
