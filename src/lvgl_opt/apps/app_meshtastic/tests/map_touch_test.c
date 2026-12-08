/* Real widgets and native touch callbacks, with only the compositor mocked. */
#define main chat_ui_regression_main
#include "chat_ui_test.c"
#undef main
#undef LV_USE_WAYLAND
#define LV_USE_WAYLAND 1
#undef LV_WAYLAND_WINDOW_H
#include <lvgl/drivers/wayland/lv_wayland_window.h>
#ifndef MESHTASTIC_TEST_TOUCH_SOURCE
#define MESHTASTIC_TEST_TOUCH_SOURCE "../../../lv_port_linux/lvgl/src/drivers/wayland/lv_wayland_touch.c"
#endif
#include MESHTASTIC_TEST_TOUCH_SOURCE
#include "../src/map_touch.c"

lv_wl_ctx_t lv_wl_ctx;
void lv_wayland_update_indevs(lv_indev_read_cb_t cb, void * data) {
    for(lv_indev_t * d=lv_indev_get_next(NULL);d;d=lv_indev_get_next(d))
        if(lv_indev_get_read_cb(d)==cb) lv_indev_set_driver_data(d,data);
}
void lv_wayland_indevs_ready(lv_indev_read_cb_t cb) {
    for(lv_indev_t * d=lv_indev_get_next(NULL);d;d=lv_indev_get_next(d))
        if(lv_indev_get_read_cb(d)==cb) lv_timer_ready(lv_indev_get_read_timer(d));
}
static struct wl_seat test_seat;
static struct wl_surface test_surface;
static lv_indev_t * native_input;
static void frame_event(void) {
    touch_handle_frame(NULL,&test_seat.touch);
    map_frame(NULL,map_touch);
    lv_indev_read(native_input);
}
static void down_event(int id, int x, int y) {
    touch_handle_down(NULL,&test_seat.touch,0,lv_tick_get(),&test_surface,id,x*256,y*256);
    map_down(NULL,map_touch,0,lv_tick_get(),&test_surface,id,x*256,y*256);
    frame_event();
}
static void motion_event(int id, int x, int y) {
    touch_handle_motion(NULL,&test_seat.touch,lv_tick_get(),id,x*256,y*256);
    map_motion(NULL,map_touch,lv_tick_get(),id,x*256,y*256);
    frame_event();
}
static void up_event(int id) {
    touch_handle_up(NULL,&test_seat.touch,0,lv_tick_get(),id);
    map_up(NULL,map_touch,0,lv_tick_get(),id);
    frame_event();
}
static void stationary_tap(int x, int y) {
    lv_tick_inc(20); down_event(0,x,y);
    ++mock.revision; render(); /* Poll repeatedly while the finger does not move. */
    up_event(0); render();
    assert(!suspended_input && !map_pinching);
}
static void choose_dropdown(lv_obj_t * field) {
    lv_obj_scroll_to_view_recursive(field,LV_ANIM_OFF); render();
    lv_area_t a; lv_obj_get_coords(field,&a);
    stationary_tap((a.x1+a.x2)/2,(a.y1+a.y2)/2);
    assert(lv_dropdown_is_open(field));
    lv_obj_t * list=lv_dropdown_get_list(field), * label_obj=lv_obj_get_child(list,0);
    lv_area_t la,ta; lv_obj_get_content_coords(list,&la); lv_obj_get_coords(label_obj,&ta);
    int line=lv_font_get_line_height(lv_obj_get_style_text_font(label_obj,0));
    int pitch=line+lv_obj_get_style_text_line_space(label_obj,0);
    unsigned choice=lv_dropdown_get_option_count(field);
    for(unsigned n=0;n<lv_dropdown_get_option_count(field);++n) {
        int cy=ta.y1+(int)n*pitch+line/2;
        if(n!=lv_dropdown_get_selected(field) && cy>=la.y1+4 && cy<=la.y2-4) {choice=n;break;}
    }
    assert(choice<lv_dropdown_get_option_count(field));
    stationary_tap((la.x1+la.x2)/2,ta.y1+(int)choice*pitch+line/2);
    assert(!lv_dropdown_is_open(field) && lv_dropdown_get_selected(field)==choice);
}
static void pinch_sequence(int cx, int cy, bool cancel) {
    unsigned before=map_zoom;
    down_event(1000,cx-30,cy); down_event(9000,cx+30,cy);
    assert(suspended_input==native_input && map_pinching);
    motion_event(1000,cx-60,cy); motion_event(9000,cx+60,cy);
    if(cancel) {
        touch_handle_cancel(NULL,&test_seat.touch); map_cancel(NULL,map_touch);
        lv_indev_read(native_input);
    } else { up_event(1000); up_event(9000); }
    render();
    assert(!suspended_input && !map_pinching);
    assert(map_zoom==before+(cancel ? 0 : 1));
}
int main(void) {
    assert(!LV_USE_GESTURE_RECOGNITION);
    lv_init(); lv_display_t * display=lv_display_create(568,1232);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_RGB888);
    lv_display_set_buffers(display,draw,NULL,sizeof(draw),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display,flush);
    mock.self=0x12345678; mock.active=mock.config_ready=true; mock.revision=mock.config_revision=1;
    strcpy(mock_config.host,"127.0.0.1"); mock_config.port=4403; mock_config.region=4; mock_config.hops=7;
    lv_wl_ctx.seat.wl_seat=&test_seat;
    lv_wl_ctx.seat.touch=lv_wayland_seat_touch_create(&test_seat);
    lv_wl_ctx.wl_display=(struct wl_display *)&test_surface;
    native_input=lv_wayland_touch_create(); lv_indev_set_display(native_input,display);
    lv_indev_set_mode(native_input,LV_INDEV_MODE_EVENT);
    lv_wl_window_t window={.body=&test_surface,.lv_indev_touch=native_input};
    lv_display_set_driver_data(display,&window);
    app_ui_create((mesh_backend_t *)&mock); render(); map_touch_poll();
    assert(map_touch && map_touch!=lv_wl_ctx.seat.touch->wl_touch);
    assert(lv_indev_get_read_cb(native_input)==touch_read);
    lv_obj_t * fields[]={region,modem_preset,hops,tx_enabled,role,power};
    int sections[]={SETTINGS_LORA,SETTINGS_LORA,SETTINGS_LORA,SETTINGS_LORA,SETTINGS_DEVICE,SETTINGS_ADVANCED};
    const int sizes[][2]={{568,1232},{1232,568},{320,480},{480,320}};
    for(unsigned sz=0;sz<4;++sz) {
        lv_display_set_resolution(display,sizes[sz][0],sizes[sz][1]); render();
        for(unsigned f=0;f<6;++f) {
            show_settings(sections[f]); render();
            lv_dropdown_set_selected(fields[f],lv_dropdown_get_option_count(fields[f])-1);
            for(unsigned round=0;round<8;++round) choose_dropdown(fields[f]);
        }
        lv_tabview_set_active(tabview,2,LV_ANIM_OFF); render(); map_set_zoom(3); render();
        lv_area_t a; lv_obj_get_coords(map_surface,&a);
        int cx=(a.x1+a.x2)/2, cy=(a.y1+a.y2)/2;
        pinch_sequence(cx,cy,false); pinch_sequence(cx,cy,true);
        /* The first single-finger drag after cancel must already work. */
        int scroll_before=lv_obj_get_scroll_x(map_surface);
        down_event(3000,cx,cy);
        motion_event(3000,cx-35,cy); motion_event(3000,cx-65,cy);
        assert(lv_obj_get_scroll_x(map_surface)!=scroll_before);
        up_event(3000); render();
        lv_obj_stop_scroll_anim(map_surface); render();
        assert(!suspended_input && !cancelled_input && !map_pinching);
        assert(lv_tabview_get_tab_active(tabview)==2);
        /* Download dropdowns are ordinary controls even inside the Map page. */
        map_download_panel_clicked(NULL); render();
        choose_dropdown(map_download_scope);
        close_map_download(); render();
        lv_obj_get_coords(map_zoom_controls,&a);
        assert(!app_ui_map_touch_allowed((a.x1+a.x2)/2,(a.y1+a.y2)/2));
        /* Extra fingers, large IDs and cancellation cannot leave input disabled. */
        unsigned zoom_before=map_zoom;
        down_event(1000,cx-30,cy); down_event(9000,cx+30,cy);
        for(int id=20000;id<20012;++id) down_event(id,cx,cy);
        assert(!map_pinching);
        for(int id=20000;id<20012;++id) up_event(id);
        up_event(1000); up_event(9000); render();
        assert(!suspended_input && !contact_count && !excess_contacts && map_zoom==zoom_before);
        /* Changing pages mid-pinch cancels it; neither release may select a new page item. */
        down_event(1000,cx-30,cy); down_event(9000,cx+30,cy); assert(map_pinching);
        show_settings(SETTINGS_LORA); map_touch_poll();
        up_event(1000); up_event(9000); render();
        assert(!map_pinching && !suspended_input && lv_tabview_get_tab_active(tabview)==3);
        assert(map_zoom==zoom_before);
        choose_dropdown(region);
        /* Two touches in Settings never acquire map input. */
        down_event(1000,5,5); down_event(9000,20,20);
        assert(!map_pinching && !suspended_input);
        up_event(1000); up_event(9000); render();
        /* A queued zoom must not apply after navigation, before its async callback. */
        lv_tabview_set_active(tabview,2,LV_ANIM_OFF); render();
        zoom_before=map_zoom;
        down_event(1000,cx-30,cy); down_event(9000,cx+30,cy);
        motion_event(1000,cx-60,cy); motion_event(9000,cx+60,cy);
        up_event(1000); up_event(9000);
        show_settings(SETTINGS_LORA); render();
        assert(map_zoom==zoom_before && !map_pinching);
        choose_dropdown(region);
    }
    map_touch_destroy(); app_ui_destroy(); lv_indev_delete(native_input);
    lv_wayland_seat_touch_delete(lv_wl_ctx.seat.touch);
    lv_display_delete(display); lv_deinit();
    puts("192 native dropdown selections, map-only pinch, cancel, page switching and return selections passed");
}
