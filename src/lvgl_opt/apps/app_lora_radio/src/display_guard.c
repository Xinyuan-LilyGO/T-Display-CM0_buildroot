#include "display_guard.h"
#include <src/display/lv_display_private.h>

/* This application owns a single Wayland display. */
static bool (*display_failed)(void);

static void refresh_when_ready(lv_timer_t * timer)
{
    lv_display_t * display = lv_timer_get_user_data(timer);
    /* Weston may withhold frame callbacks while the window is hidden. Keep
     * input/radio timers running and retain invalidations until it is ready.
     * Do not fake flush_ready: the compositor still owns the previous frame. */
    if(display->flushing || (display_failed && display_failed())) return;
    lv_display_refr_timer(timer);
}

void lora_display_guard_init(lv_display_t * display, bool (*connection_failed)(void))
{
    display_failed = connection_failed;
    if(display && lv_display_get_render_mode(display) == LV_DISPLAY_RENDER_MODE_DIRECT)
        lv_timer_set_cb(lv_display_get_refr_timer(display), refresh_when_ready);
}
