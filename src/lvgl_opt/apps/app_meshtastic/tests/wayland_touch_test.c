#include <assert.h>
#include <stdio.h>
#include <lvgl/lvgl.h>
/* Only the compositor API is mocked. Compile the actual touch callbacks,
 * private seat struct and LVGL gesture recognizers used by the application. */
#undef LV_USE_WAYLAND
#define LV_USE_WAYLAND 1
#undef LV_WAYLAND_WINDOW_H
#include <lvgl/drivers/wayland/lv_wayland_window.h>
#include "../../../lv_port_linux/lvgl/src/drivers/wayland/lv_wayland_touch.c"

lv_wl_ctx_t lv_wl_ctx;
static unsigned ready_count;
void lv_wayland_update_indevs(lv_indev_read_cb_t read_cb, void * data) { (void)read_cb; (void)data; }
void lv_wayland_indevs_ready(lv_indev_read_cb_t read_cb) { (void)read_cb; ++ready_count; }
static void read_touch(lv_indev_t * input, lv_indev_data_t * data) {
    *data=(lv_indev_data_t){0}; touch_read(input,data);
}
int main(void) {
    lv_init();
    lv_display_t * display=lv_display_create(568,1168);
    struct wl_seat seat={0}; struct wl_surface surface={0};
    lv_wl_seat_touch_t * state=lv_wayland_seat_touch_create(&seat);
    lv_wl_ctx.seat.touch=state;
    lv_indev_t * input=lv_wayland_touch_create();
    lv_indev_data_t data;
    touch_handle_down(NULL,&seat.touch,0,1,&surface,1000,200*256,300*256);
    read_touch(input,&data); assert(data.state==LV_INDEV_STATE_PRESSED && data.point.x==200 && data.point.y==300);
    /* Timer reads with no new Wayland motion must not jump to (0,0). */
    read_touch(input,&data); assert(data.state==LV_INDEV_STATE_PRESSED && data.point.x==200 && data.point.y==300);
    touch_handle_down(NULL,&seat.touch,0,2,&surface,9000,280*256,300*256);
    read_touch(input,&data);
    touch_handle_motion(NULL,&seat.touch,3,1000,160*256,300*256);
    touch_handle_motion(NULL,&seat.touch,3,9000,320*256,300*256);
    read_touch(input,&data); read_touch(input,&data);
    assert(data.gesture_type[LV_INDEV_GESTURE_PINCH]==LV_INDEV_GESTURE_PINCH);
    lv_indev_gesture_recognizer_t * pinch=data.gesture_data[LV_INDEV_GESTURE_PINCH];
    assert(pinch && pinch->scale>1.9f && pinch->scale<2.1f && data.point.x==160);
    touch_handle_up(NULL,&seat.touch,0,4,1000);
    read_touch(input,&data); assert(data.state==LV_INDEV_STATE_RELEASED && data.point.x==160);
    read_touch(input,&data); assert(data.state==LV_INDEV_STATE_PRESSED && data.point.x==320);
    touch_handle_cancel(NULL,&seat.touch); assert(ready_count==1);
    read_touch(input,&data); assert(data.state==LV_INDEV_STATE_RELEASED);
    for(unsigned i=0;i<10;++i) assert(!state->touch_used[i]);
    read_touch(input,&data);
    /* Release followed by a fresh drag must not retain a second finger. */
    touch_handle_down(NULL,&seat.touch,0,4,&surface,123456,100*256,110*256);
    read_touch(input,&data); assert(data.point.x==100 && data.state==LV_INDEV_STATE_PRESSED);
    touch_handle_motion(NULL,&seat.touch,5,123456,120*256,130*256);
    read_touch(input,&data); assert(data.point.x==120 && data.point.y==130);
    touch_handle_up(NULL,&seat.touch,0,6,123456);
    read_touch(input,&data); assert(data.state==LV_INDEV_STATE_RELEASED && data.point.x==120);
    /* Excess contacts cannot write beyond the ten available slots. */
    for(int i=0;i<20;++i) touch_handle_down(NULL,&seat.touch,0,7,&surface,i,100*256,100*256);
    for(unsigned i=0;i<10;++i) assert(state->touch_used[i] && state->touch_ids[i]==(int)i);
    touch_handle_cancel(NULL,&seat.touch); read_touch(input,&data);
    lv_indev_delete(input); lv_wayland_seat_touch_delete(state);
    lv_display_delete(display); lv_deinit();
    puts("Wayland stationary contacts, large ids, pinch, cancellation, release and bounded slots passed");
}
