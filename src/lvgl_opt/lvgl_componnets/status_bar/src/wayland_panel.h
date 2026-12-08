#ifndef LVGL_STATUS_BAR_WAYLAND_PANEL_H
#define LVGL_STATUS_BAR_WAYLAND_PANEL_H

#include <signal.h>
#include <stdint.h>

#include <lvgl/lvgl.h>

typedef struct wayland_panel wayland_panel_t;

wayland_panel_t * wayland_panel_create(uint32_t fallback_width, uint32_t height,
                                       const volatile sig_atomic_t * stop_requested);
int wayland_panel_dispatch(wayland_panel_t * panel, int timeout_ms);
/* Apply pending configure events outside LVGL rendering, before lv_timer_handler(). */
int wayland_panel_update(wayland_panel_t * panel);
void wayland_panel_destroy(wayland_panel_t * panel);

#endif
