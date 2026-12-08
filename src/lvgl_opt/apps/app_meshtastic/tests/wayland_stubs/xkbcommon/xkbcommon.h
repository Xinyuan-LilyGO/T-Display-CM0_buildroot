/* XKB/compositor boundary only. Production conversion and queue are compiled
 * from lv_wayland_keyboard.c. These keysyms use the X11/XKB published values. */
#ifndef MESH_TEST_XKB_H
#define MESH_TEST_XKB_H
#include <stdint.h>
#include <string.h>
typedef uint32_t xkb_keysym_t;
struct xkb_context { int unused; };
struct xkb_keymap { int unused; };
struct xkb_state { xkb_keysym_t symbol; bool ctrl; bool alt; };
#define XKB_MOD_NAME_CTRL "Control"
#define XKB_MOD_NAME_ALT "Mod1"
#define XKB_STATE_MODS_EFFECTIVE 8
#define XKB_CONTEXT_NO_FLAGS 0
#define XKB_KEYMAP_FORMAT_TEXT_V1 1
#define XKB_KEY_NoSymbol 0
#define XKB_KEY_space 0x20
#define XKB_KEY_asciitilde 0x7e
#define XKB_KEY_BackSpace 0xff08
#define XKB_KEY_Tab 0xff09
#define XKB_KEY_Return 0xff0d
#define XKB_KEY_Escape 0xff1b
#define XKB_KEY_Home 0xff50
#define XKB_KEY_Left 0xff51
#define XKB_KEY_Up 0xff52
#define XKB_KEY_Right 0xff53
#define XKB_KEY_Down 0xff54
#define XKB_KEY_Prior 0xff55
#define XKB_KEY_Next 0xff56
#define XKB_KEY_End 0xff57
#define XKB_KEY_Delete 0xffff
#define XKB_KEY_ISO_Left_Tab 0xfe20
#define XKB_KEY_KP_Space 0xff80
#define XKB_KEY_KP_Tab 0xff89
#define XKB_KEY_KP_Enter 0xff8d
#define XKB_KEY_KP_Home 0xff95
#define XKB_KEY_KP_Left 0xff96
#define XKB_KEY_KP_Up 0xff97
#define XKB_KEY_KP_Right 0xff98
#define XKB_KEY_KP_Down 0xff99
#define XKB_KEY_KP_Prior 0xff9a
#define XKB_KEY_KP_Next 0xff9b
#define XKB_KEY_KP_End 0xff9c
#define XKB_KEY_KP_Delete 0xff9f
#define XKB_KEY_KP_Equal 0xffbd
#define XKB_KEY_KP_Multiply 0xffaa
#define XKB_KEY_KP_Add 0xffab
#define XKB_KEY_KP_Separator 0xffac
#define XKB_KEY_KP_Subtract 0xffad
#define XKB_KEY_KP_Decimal 0xffae
#define XKB_KEY_KP_Divide 0xffaf
#define XKB_KEY_KP_0 0xffb0
#define XKB_KEY_KP_9 0xffb9
static inline struct xkb_context * xkb_context_new(int flags) { (void)flags; static struct xkb_context c; return &c; }
static inline void xkb_context_unref(struct xkb_context * c) { (void)c; }
static inline void xkb_keymap_unref(struct xkb_keymap * k) { (void)k; }
static inline void xkb_state_unref(struct xkb_state * s) { (void)s; }
static inline struct xkb_keymap * xkb_keymap_new_from_string(struct xkb_context * c, const char * text, int format, int flags) {
    (void)c; (void)text; (void)format; (void)flags; static struct xkb_keymap k; return &k;
}
static inline struct xkb_state * xkb_state_new(struct xkb_keymap * k) { (void)k; static struct xkb_state s; return &s; }
static inline int xkb_state_key_get_syms(struct xkb_state * s, uint32_t code, const xkb_keysym_t ** symbols) {
    (void)code; *symbols=&s->symbol; return 1;
}
static inline void xkb_state_update_mask(struct xkb_state * s, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f) {
    (void)s; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f;
}
static inline int xkb_state_mod_name_is_active(struct xkb_state * s, const char * name, int flags) {
    (void)flags; return !strcmp(name,XKB_MOD_NAME_CTRL) ? s->ctrl : s->alt;
}
static inline uint32_t xkb_keysym_to_utf32(xkb_keysym_t symbol) {
    if(symbol >= 0x20 && symbol <= 0xff) return symbol;
    if((symbol & 0xff000000) == 0x01000000) return symbol & 0xffffff;
    return 0;
}
#endif
