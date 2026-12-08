/* Minimal compositor boundary for exercising the real LVGL touch driver. */
#ifndef MESH_TEST_WAYLAND_PROTOCOL_H
#define MESH_TEST_WAYLAND_PROTOCOL_H
#include <stdint.h>
typedef int32_t wl_fixed_t;
struct wl_registry;
struct wl_touch { void * user_data; };
struct wl_keyboard { void * user_data; };
struct wl_seat { struct wl_touch touch, extra_touch; struct wl_keyboard keyboard; unsigned touch_requests; };
struct wl_surface { int unused; };
struct wl_array { int unused; };
#define WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 1
#define WL_KEYBOARD_KEY_STATE_RELEASED 0
#define WL_KEYBOARD_KEY_STATE_PRESSED 1
#define WL_KEYBOARD_REPEAT_INFO_SINCE_VERSION 4
struct wl_keyboard_listener {
    void (*keymap)(void *, struct wl_keyboard *, uint32_t, int, uint32_t);
    void (*enter)(void *, struct wl_keyboard *, uint32_t, struct wl_surface *, struct wl_array *);
    void (*leave)(void *, struct wl_keyboard *, uint32_t, struct wl_surface *);
    void (*key)(void *, struct wl_keyboard *, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*modifiers)(void *, struct wl_keyboard *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*repeat_info)(void *, struct wl_keyboard *, int32_t, int32_t);
};
static inline struct wl_keyboard * wl_seat_get_keyboard(struct wl_seat * s) { return &s->keyboard; }
static inline void * wl_keyboard_get_user_data(struct wl_keyboard * k) { return k->user_data; }
static inline void wl_keyboard_set_user_data(struct wl_keyboard * k, void * data) { k->user_data=data; }
static inline void wl_keyboard_add_listener(struct wl_keyboard * k, const struct wl_keyboard_listener * l, void * d) { (void)k; (void)l; (void)d; }
static inline void wl_keyboard_destroy(struct wl_keyboard * k) { (void)k; }
struct wl_touch_listener {
    void (*down)(void *, struct wl_touch *, uint32_t, uint32_t, struct wl_surface *, int32_t, wl_fixed_t, wl_fixed_t);
    void (*up)(void *, struct wl_touch *, uint32_t, uint32_t, int32_t);
    void (*motion)(void *, struct wl_touch *, uint32_t, int32_t, wl_fixed_t, wl_fixed_t);
    void (*frame)(void *, struct wl_touch *);
    void (*cancel)(void *, struct wl_touch *);
};
static inline int wl_fixed_to_int(wl_fixed_t v) { return v / 256; }
static inline struct wl_touch * wl_seat_get_touch(struct wl_seat * s) { return s->touch_requests++ ? &s->extra_touch : &s->touch; }
static inline void * wl_touch_get_user_data(struct wl_touch * t) { return t->user_data; }
static inline void wl_touch_set_user_data(struct wl_touch * t, void * data) { t->user_data=data; }
static inline void wl_touch_add_listener(struct wl_touch * t, const struct wl_touch_listener * l, void * d) { (void)t; (void)l; (void)d; }
static inline void wl_touch_destroy(struct wl_touch * t) { (void)t; }
#endif
