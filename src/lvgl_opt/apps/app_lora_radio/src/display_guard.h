#ifndef LORA_DISPLAY_GUARD_H
#define LORA_DISPLAY_GUARD_H

#include <lvgl/lvgl.h>

/* Install only on the Wayland SHM/direct display. */
void lora_display_guard_init(lv_display_t * display, bool (*connection_failed)(void));

#endif
