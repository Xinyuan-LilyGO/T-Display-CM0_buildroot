#include <assert.h>
#include <stdio.h>
#include "../src/display_guard.h"
#include <src/display/lv_display_private.h>

static unsigned frames, ticks;
static bool disconnected;
static bool connection_failed(void) { return disconnected; }
static unsigned char buffer1[80 * 80 * 4], buffer2[80 * 80 * 4];
static void flush(lv_display_t * display, const lv_area_t * area, uint8_t * pixels)
{
    (void)area; (void)pixels;
    if(lv_display_flush_is_last(display)) ++frames;
    else lv_display_flush_ready(display);
    // Withhold the last frame callback, just as Weston may do when occluded.
}
static void should_never_wait(lv_display_t * display)
{
    (void)display;
    assert(0 && "UI entered a blocking flush wait");
}
static void heartbeat(lv_timer_t * timer) { (void)timer; ++ticks; }
static void run_ticks(unsigned n)
{
    for(unsigned i = 0; i < n; ++i) { lv_tick_inc(40); lv_timer_handler(); }
}
int main(void)
{
    lv_init();
    // Exercise both unrotated double buffers and rotated single-buffer mode.
    for(unsigned buffers = 1; buffers <= 2; ++buffers) {
        frames = ticks = 0;
        disconnected = false;
        lv_display_t * display = lv_display_create(80, 80);
        lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
        lv_display_set_buffers(display, buffer1, buffers == 2 ? buffer2 : NULL,
                               sizeof(buffer1), LV_DISPLAY_RENDER_MODE_DIRECT);
        lv_display_set_flush_cb(display, flush);
        lv_display_set_flush_wait_cb(display, should_never_wait);
        lora_display_guard_init(display, connection_failed);
        lv_timer_t * timer = lv_timer_create(heartbeat, 40, NULL);
        lv_obj_t * label = lv_label_create(lv_display_get_screen_active(display));
        lv_label_set_text(label, "before");
        run_ticks(1);
        assert(frames == 1 && display->flushing);
        lv_label_set_text(label, "after");
        run_ticks(100);
        assert(frames == 1 && ticks >= 100 && display->flushing && display->inv_p);
        // Completion resumes drawing the accumulated invalidation.
        lv_display_flush_ready(display);
        run_ticks(1);
        assert(frames == 2 && display->flushing && !display->inv_p);
        lv_display_flush_ready(display);
        disconnected = true;
        lv_label_set_text(label, "offline");
        run_ticks(3);
        assert(frames == 2 && display->inv_p); // Don't submit to a dead connection.
        lv_timer_delete(timer);
        lv_display_delete(display);
    }
    lv_deinit();
    puts("Missing frame callbacks keep timers responsive; drawing resumes safely.");
    return 0;
}
