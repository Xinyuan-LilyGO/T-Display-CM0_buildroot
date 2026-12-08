#include "app_ui.h"
#include "map_downloader.h"
#include "chat_state.h"
#include <lvgl/lvgl.h>
/* This bundled LVGL keeps the PNG decoder session layout in its private API. */
#include <src/image/lv_image_decoder_private.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#define BG 0xEDF2EF
#define PAPER 0xFFFFFF
#define INK 0x183A2C
#define MUTED 0x65796D
#define GREEN 0x246B45
#define SOFT 0xE5F3E9
#define LINE 0xD6E3D9
#define RED 0xB4483C
#define TAB_BLUE 0x2F73D9
#define TAB_TINT 0xEAF2FF
#define TAB_BAR 0xF7F9FC
#define MAP_TILE_SIZE 256
#define MAP_GRID_MAX 8
#define MAP_PI 3.14159265358979323846
#ifndef MESHTASTIC_BUILTIN_MAP_DIR
#define MESHTASTIC_BUILTIN_MAP_DIR "/usr/share/meshtastic/basemap"
#endif
static mesh_backend_t * backend;
static mesh_snapshot_t state, previous;
static lv_obj_t * screen, * app_header, * body, * workspace, * workspace_content, * tabview, * tabbar, * keyboard;
static lv_obj_t * state_label, * header_status, * identity, * metrics, * notice, * channel_label;
static lv_obj_t * device_name_label, * device_avatar, * connection_identity;
static lv_obj_t * header_title, * header_activity, * header_device, * header_link, * header_link_symbol;
static lv_obj_t * header_link_lines[3], * header_tx, * header_rx;
static lv_obj_t * activity_popup, * activity_close, * activity_tx, * activity_rx;
static lv_obj_t * pages[4], * log_list, * node_list, * node_heading, * node_title, * node_search, * input, * byte_label;
static lv_obj_t * chat_home, * conversation_list, * chat_thread, * chat_title, * chat_avatar;
static lv_obj_t * chat_options, * chat_actions_overlay, * chat_menu, * chat_menu_clear, * chat_menu_cancel;
static lv_obj_t * chat_clear_panel, * chat_clear_title, * chat_clear_target, * chat_clear_text, * chat_clear_confirm, * chat_clear_cancel;
static uint32_t clear_chat_peer, clear_chat_sequence, clear_chat_generation;
static unsigned clear_chat_channel;
static bool clear_chat_confirming;
static bool clear_chat_result;
static uint64_t clear_chat_save_revision;
static size_t clear_chat_removed, clear_chat_pending;
static int clear_chat_save_status = -1;
static lv_obj_t * chat_list_page, * chat_list_title, * contact_search;
static lv_obj_t * chat_category_buttons[2], * chat_category_counts[2], * chat_category_badges[2];
static lv_obj_t * node_list_page, * node_detail_page, * node_detail_body, * node_detail_title, * node_detail_avatar;
static lv_obj_t * node_detail_hint, * node_message_button;
enum { NODE_MORE, NODE_POSITION, NODE_SECTIONS };
static lv_obj_t * node_section_bodies[NODE_SECTIONS], * node_section_buttons[NODE_SECTIONS];
static lv_obj_t * node_section_arrows[NODE_SECTIONS], * node_section_hints[NODE_SECTIONS];
enum { NODE_ID, NODE_NUMBER, NODE_SHORT, NODE_ROLE, NODE_HEARD, NODE_CHANNEL, NODE_HOPS,
       NODE_RSSI, NODE_SNR, NODE_SOURCE, NODE_BATTERY, NODE_VOLTAGE, NODE_LAT, NODE_LON, NODE_FIELDS };
static lv_obj_t * node_values[NODE_FIELDS];
static uint32_t selected_node;
static bool node_list_dirty, node_detail_dirty, chat_list_dirty, messages_dirty, rendering_messages;
static bool follow_messages;
#define CHAT_PAGE_SIZE 40
static size_t chat_visible_limit = CHAT_PAGE_SIZE;
static bool history_prepend_pending;
static lv_obj_t * map_surface, * map_status, * map_zoom_label, * map_zoom_out, * map_zoom_in, * map_fit, * map_download, * map_download_status;
static lv_obj_t * map_download_scope;
static lv_obj_t * map_view, * map_zoom_controls, * map_attribution;
static lv_obj_t * map_download_panel, * map_download_toggle, * map_download_close, * map_download_progress;
static unsigned map_displayed_tiles;
static uint32_t map_selected_node;
static uint32_t map_last_refresh;
static lv_obj_t * host, * port, * region, * modem_preset, * node_name, * short_name;
static lv_obj_t * channel, * key, * slot, * frequency_offset, * frequency_override, * power, * hops, * role, * tx_enabled, * frequency_label;
static lv_obj_t * start_button, * stop_button, * send_button, * announce_button, * radio_hint, * start_caption;
enum { SETTINGS_DEVICE, SETTINGS_LORA, SETTINGS_CHANNEL, SETTINGS_ADVANCED, SETTINGS_CONNECTION, SETTINGS_COUNT };
static const char * settings_titles[] = {"Device", "LoRa", "Primary channel", "Advanced radio", "Connection"};
static lv_obj_t * settings_home, * settings_content, * settings_title, * settings_back, * settings_footer, * connect_button;
static lv_obj_t * settings_sections[SETTINGS_COUNT], * settings_entries[SETTINGS_COUNT], * settings_summaries[SETTINGS_COUNT];
static lv_obj_t * settings_rows[6];
static int settings_section = -1;
static int32_t settings_home_scroll;
static lv_timer_t * timer;
static lv_group_t * group;
static bool exiting;
static mesh_chat_t chats[MESH_CHATS_MAX];
static size_t chat_count;
static int active_chat = -1;
typedef enum { CHAT_HOME, CHAT_CHANNELS, CHAT_DIRECT } chat_section_t;
static chat_section_t chat_section;
static int32_t chat_list_scroll[2];
static char map_root[256], map_source_root[256];
static char map_builtin_root[256] = MESHTASTIC_BUILTIN_MAP_DIR;
static bool map_view_error;
static char map_tile_paths[64][388];
static size_t map_tile_count;
static unsigned map_zoom = 12;
static double map_center_lat, map_center_lon;
static bool map_center_valid;
static bool map_recenter_requested;
static bool map_rendering, map_pan_pending, map_dirty, map_bounding_scroll;
static int map_base_x, map_base_y;
static int map_columns, map_rows, map_tile_pitch = MAP_TILE_SIZE;
static unsigned map_loaded_zoom;
static uint64_t map_tiles_mask;
static unsigned map_tile_levels[MAP_GRID_MAX * MAP_GRID_MAX];
static bool map_pinching;
static unsigned map_pinch_start_zoom, map_pinch_zoom;
static mesh_map_downloader_t * map_downloader;
static char map_download_root[256];
static char map_tile_server[256];
static bool map_download_was_active;
static bool radio_dirty, radio_loaded, radio_updating;
static lv_obj_t * radio_save_status;
static uint32_t radio_loaded_revision;
static bool auto_connect;
static unsigned reconnect_ticks;
static bool layout_orientation_valid, layout_wide;
static bool adjusting_tab_layout;
/* Keep UNSET visible. meshtasticd can boot with region=0 and disables TX
 * until the user chooses a legal region; silently showing US here made the
 * form look configured while the daemon was still refusing radio packets. */
static const unsigned region_values[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 33, 34, 35, 36, 37, 29, 30, 31, 32};
static unsigned region_index(unsigned value) { for(unsigned i = 0; i < sizeof(region_values) / sizeof(region_values[0]); ++i) if(region_values[i] == value) return i; return 0; }
static unsigned region_value(unsigned index) { return index < sizeof(region_values) / sizeof(region_values[0]) ? region_values[index] : 1; }
static const unsigned role_values[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
static unsigned role_index(unsigned value) { for(unsigned i = 0; i < sizeof(role_values) / sizeof(role_values[0]); ++i) if(role_values[i] == value) return i; return 0; }
static unsigned role_value(unsigned index) { return index < sizeof(role_values) / sizeof(role_values[0]) ? role_values[index] : 0; }
static void layout(void);
static void refresh(lv_timer_t * unused);
static void render_nodes(void);
static void render_conversations(void);
static void bubble_clicks(lv_obj_t * parent);
static void update_chat_header(void);
static void mark_chat_read(void);
static void update_chat_categories(void);
static void update_send_button(void);
static void refresh_visible_pages(void);
static void open_node_chat(lv_event_t * e);
static bool text_contains(const char * text, const char * query);
static uint32_t node_color(uint32_t id);
static void render_map(void);
static void update_frequency_label(void);
static void update_settings_summaries(void);
static void keyboard_sync_focus(void);
static void close_chat_actions(void) {
    clear_chat_confirming = false;
    clear_chat_result = false;
    if(!chat_actions_overlay || lv_obj_is_hidden(chat_actions_overlay)) return;
    lv_obj_set_hidden(chat_actions_overlay, true);
    if(group) {
        keyboard_sync_focus();
        if(chat_options && lv_obj_get_group(chat_options) == group) lv_group_focus_obj(chat_options);
    }
}
static void close_activity(void) { if(activity_popup) lv_obj_set_hidden(activity_popup, true); }
static void close_map_download(void) {
    if(map_download_scope && lv_dropdown_is_open(map_download_scope)) lv_dropdown_close(map_download_scope);
    if(map_download_panel) lv_obj_set_hidden(map_download_panel, true);
}
static bool object_within(lv_obj_t * obj, lv_obj_t * parent) {
    if(!parent) return false;
    for(; obj; obj = lv_obj_get_parent(obj)) if(obj == parent) return true;
    return false;
}
static bool defer_content_rebuild(lv_obj_t * content) {
    /* Deleting a pressed row resets LVGL's input target, even if the finger
     * never moved. Keep it alive through release/click and retry next refresh.
     * Use public input state so touch, mouse and keyboard activation agree. */
    for(lv_indev_t * d = lv_indev_get_next(NULL); d; d = lv_indev_get_next(d)) {
        if(lv_indev_get_display(d) == lv_obj_get_display(content) &&
           lv_indev_get_state(d) == LV_INDEV_STATE_PRESSED) return true;
    }
    return lv_obj_is_scrolling(content);
}
static void activity_pointer_event(lv_event_t * e) {
    /* Observe the press without consuming it: outside controls and tabs must
     * still work on the very first tap while the small popover is open. */
    lv_obj_t * target = (lv_obj_t *)lv_event_get_param(e);
    if(activity_popup && !lv_obj_is_hidden(activity_popup) && !object_within(target, activity_popup) &&
       !object_within(target, header_activity) && !object_within(target, header_device)) close_activity();
    if(map_download_panel && !lv_obj_is_hidden(map_download_panel) && !object_within(target, map_download_panel) &&
       !object_within(target, map_download_toggle) &&
       !(lv_dropdown_is_open(map_download_scope) && object_within(target, lv_dropdown_get_list(map_download_scope)))) close_map_download();
}
static void plain(lv_obj_t * obj) {
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_scrollable(obj, false);
}
static lv_obj_t * label(lv_obj_t * parent, const char * text, uint32_t color) {
    lv_obj_t * obj = lv_label_create(parent); lv_obj_set_width(obj, lv_pct(100));
    lv_label_set_text(obj, text); lv_obj_set_style_text_color(obj, lv_color_hex(color), 0); return obj;
}
static lv_obj_t * row(lv_obj_t * parent) {
    lv_obj_t * obj = lv_obj_create(parent); plain(obj);
    lv_obj_set_size(obj, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_ROW); lv_obj_set_style_pad_column(obj, 8, 0);
    lv_obj_set_flex_align(obj, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER); return obj;
}
static lv_obj_t * panel(lv_obj_t * parent);
static lv_obj_t * form_column(lv_obj_t * parent) {
    lv_obj_t * obj = lv_obj_create(parent); plain(obj);
    lv_obj_set_width(obj, 0); lv_obj_set_height(obj, LV_SIZE_CONTENT); lv_obj_set_flex_grow(obj, 1);
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(obj, 4, 0);
    return obj;
}
static lv_obj_t * form_section(lv_obj_t * parent, const char * title) {
    lv_obj_t * obj = panel(parent);
    lv_obj_set_width(obj, lv_pct(100)); lv_obj_set_height(obj, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(obj, 10, 0); lv_obj_set_style_pad_row(obj, 7, 0);
    lv_obj_set_scrollable(obj, false);
    lv_obj_t * heading = label(obj, title, INK);
    lv_obj_set_style_text_font(heading, &lv_font_montserrat_20, 0);
    return obj;
}
static lv_obj_t * panel(lv_obj_t * parent) {
    lv_obj_t * obj = lv_obj_create(parent);
    lv_obj_set_style_bg_color(obj, lv_color_hex(PAPER), 0); lv_obj_set_style_border_color(obj, lv_color_hex(LINE), 0);
    lv_obj_set_style_border_width(obj, 1, 0); lv_obj_set_style_radius(obj, 12, 0);
    lv_obj_set_style_pad_all(obj, 14, 0); lv_obj_set_style_pad_row(obj, 12, 0);
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_COLUMN); lv_obj_set_scroll_dir(obj, LV_DIR_VER); return obj;
}
static lv_obj_t * button(lv_obj_t * parent, const char * text, lv_event_cb_t cb, void * data) {
    lv_obj_t * obj = lv_button_create(parent);
    lv_obj_set_size(obj, 0, 44); lv_obj_set_flex_grow(obj, 1);
    lv_obj_set_style_bg_color(obj, lv_color_hex(GREEN), 0); lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_radius(obj, 8, 0); lv_obj_set_style_pad_all(obj, 4, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_t * text_obj = label(obj, text, PAPER); lv_obj_set_style_text_align(text_obj, LV_TEXT_ALIGN_CENTER, 0); lv_obj_center(text_obj);
    lv_obj_add_event_cb(obj, cb, LV_EVENT_CLICKED, data); return obj;
}
static lv_obj_t * map_tool_button(lv_obj_t * parent, const char * text, int width, lv_event_cb_t cb, void * data) {
    lv_obj_t * obj = button(parent, text, cb, data);
    lv_obj_set_size(obj, width, 44); lv_obj_set_flex_grow(obj, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(PAPER), 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(SOFT), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(obj, 1, 0); lv_obj_set_style_border_color(obj, lv_color_hex(LINE), 0);
    lv_obj_set_style_radius(obj, 10, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(obj, 0), lv_color_hex(GREEN), 0);
    return obj;
}
static void enabled(lv_obj_t * obj, bool value) { if(value) lv_obj_remove_state(obj, LV_STATE_DISABLED); else lv_obj_add_state(obj, LV_STATE_DISABLED); }
static void tab_icon_path(lv_layer_t * layer, const lv_area_t * area, lv_color_t color,
                          const lv_point_t * points, unsigned count) {
    lv_draw_line_dsc_t line; lv_draw_line_dsc_init(&line);
    line.color = color; line.width = 2; line.round_start = line.round_end = true;
    for(unsigned i = 1; i < count; ++i) {
        line.p1.x = area->x1 + points[i - 1].x; line.p1.y = area->y1 + points[i - 1].y;
        line.p2.x = area->x1 + points[i].x; line.p2.y = area->y1 + points[i].y;
        lv_draw_line(layer, &line);
    }
}
static void tab_icon_circle(lv_layer_t * layer, const lv_area_t * area, lv_color_t color, int x, int y, unsigned radius) {
    lv_draw_arc_dsc_t arc; lv_draw_arc_dsc_init(&arc);
    arc.center = (lv_point_t){area->x1 + x, area->y1 + y}; arc.radius = (uint16_t)radius;
    arc.color = color; arc.width = 2; arc.start_angle = 0; arc.end_angle = 360;
    lv_draw_arc(layer, &arc);
}
static void tab_icon_draw(lv_event_t * e) {
    lv_obj_t * obj = lv_event_get_target_obj(e);
    lv_layer_t * layer = lv_event_get_layer(e); lv_area_t area; lv_obj_get_coords(obj, &area);
    /* Use the native tab button's text color, including its checked state. */
    lv_color_t color = lv_obj_get_style_text_color(lv_obj_get_parent(obj), LV_PART_MAIN);
    unsigned index = (unsigned)(uintptr_t)lv_event_get_user_data(e);
    static const lv_point_t chat[] = {{4,2},{18,2},{20,4},{20,14},{18,16},{10,16},{5,20},{5,16},{4,16},{2,14},{2,4},{4,2}};
    static const lv_point_t nodes[][2] = {{{10,7},{5,14}},{{12,7},{17,14}},{{7,17},{15,17}}};
    static const lv_point_t map[] = {{2,5},{8,2},{14,5},{20,2},{20,17},{14,20},{8,17},{2,20},{2,5}};
    static const lv_point_t folds[][2] = {{{8,2},{8,17}},{{14,5},{14,20}}};
    static const lv_point_t teeth[][2] = {{{11,1},{11,4}},{{18,4},{16,6}},{{21,11},{18,11}},{{18,18},{16,16}},
                                        {{11,21},{11,18}},{{4,18},{6,16}},{{1,11},{4,11}},{{4,4},{6,6}}};
    if(index == 0) tab_icon_path(layer, &area, color, chat, sizeof(chat) / sizeof(chat[0]));
    else if(index == 1) {
        for(unsigned i = 0; i < 3; ++i) tab_icon_path(layer, &area, color, nodes[i], 2);
        tab_icon_circle(layer, &area, color, 11, 4, 4);
        tab_icon_circle(layer, &area, color, 4, 17, 4);
        tab_icon_circle(layer, &area, color, 18, 17, 4);
    } else if(index == 2) {
        tab_icon_path(layer, &area, color, map, sizeof(map) / sizeof(map[0]));
        for(unsigned i = 0; i < 2; ++i) tab_icon_path(layer, &area, color, folds[i], 2);
    } else {
        tab_icon_circle(layer, &area, color, 11, 11, 8);
        tab_icon_circle(layer, &area, color, 11, 11, 3);
        for(unsigned i = 0; i < 8; ++i) tab_icon_path(layer, &area, color, teeth[i], 2);
    }
}
static void hide_keyboard(void) {
    uint32_t active_tab = lv_tabview_get_tab_active(tabview);
    bool was_adjusting = adjusting_tab_layout; adjusting_tab_layout = true;
    lv_keyboard_set_textarea(keyboard, NULL); lv_obj_set_hidden(keyboard, true); layout();
    /* In landscape the tab pages are stacked vertically. Resizing them when
     * closing the keyboard must not turn the old scroll offset into a new tab. */
    lv_tabview_set_active(tabview, active_tab, LV_ANIM_OFF);
    adjusting_tab_layout = was_adjusting;
}
static void keyboard_event(lv_event_t * e) {
    lv_event_code_t code = lv_event_get_code(e);
    if(code == LV_EVENT_READY || code == LV_EVENT_CANCEL) hide_keyboard();
}
/* Tabview keeps inactive pages offscreen, not hidden. Build the keyboard order
 * from the current page only, while keeping the header and native tabs usable.
 * Compare first so ordinary typing does not defocus/rebuild the group. */
static bool keyboard_walk(lv_obj_t * obj, bool add, uint32_t * index) {
    if(lv_obj_is_hidden(obj) || obj == keyboard) return true;
    for(unsigned i = 0; i < 4; ++i)
        if(obj == pages[i] && i != lv_tabview_get_tab_active(tabview)) return true;
    bool matches = true;
    bool node_card = lv_obj_get_parent(obj) == node_list && lv_obj_check_type(obj, &lv_obj_class);
    if(lv_obj_is_group_def(obj) || node_card) {
        if(add) {
            lv_group_add_obj(group, obj);
            lv_obj_set_style_outline_color(obj, lv_color_hex(TAB_BLUE), LV_STATE_FOCUS_KEY);
            lv_obj_set_style_outline_width(obj, 2, LV_STATE_FOCUS_KEY);
            lv_obj_set_style_outline_pad(obj, 1, LV_STATE_FOCUS_KEY);
        } else if(lv_group_get_obj_by_index(group, *index) != obj) matches = false;
        ++*index;
    }
    for(uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        if(!keyboard_walk(lv_obj_get_child(obj, (int32_t)i), add, index)) matches = false;
    return matches;
}
static void keyboard_sync_focus(void) {
    uint32_t count = 0;
    lv_obj_t * focus_root = chat_actions_overlay && !lv_obj_is_hidden(chat_actions_overlay) ? chat_actions_overlay : screen;
    bool matches = keyboard_walk(focus_root, false, &count);
    if(matches && count == lv_group_get_obj_count(group)) return;
    lv_obj_t * focused = lv_group_get_focused(group);
    lv_group_focus_freeze(group, true);
    lv_group_remove_all_objs(group);
    count = 0; keyboard_walk(focus_root, true, &count);
    lv_group_focus_freeze(group, false);
    if(focused && lv_obj_get_group(focused) == group && !lv_obj_has_state(focused, LV_STATE_DISABLED))
        lv_group_focus_obj(focused);
    else if(focus_root == chat_actions_overlay)
        lv_group_focus_obj(lv_obj_is_hidden(chat_menu) ? chat_clear_cancel : chat_menu_cancel);
    else lv_group_focus_obj(lv_tabview_get_tab_button(tabview, lv_tabview_get_tab_active(tabview)));
}
static void external_keyboard_event(lv_event_t * e) {
    lv_indev_t * indev = lv_event_get_target(e);
    if(!keyboard || !group || lv_indev_get_state(indev) != LV_INDEV_STATE_PRESSED) return;
    if(!lv_obj_is_hidden(keyboard)) hide_keyboard();
    if(lv_indev_get_key(indev) == LV_KEY_ESC) {
        close_activity(); close_map_download(); close_chat_actions();
    }
    keyboard_sync_focus();
    lv_obj_t * focused = lv_group_get_focused(group);
    if(focused) lv_obj_add_state(focused, LV_STATE_FOCUS_KEY);
}
static void tab_changed(lv_event_t * e) {
    if(adjusting_tab_layout) return;
    close_chat_actions();
    app_ui_map_pinch_end(false);
    close_activity();
    close_map_download();
    if(lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED && keyboard && !lv_obj_is_hidden(keyboard)) hide_keyboard();
    if(chat_thread && keyboard) refresh_visible_pages();
    if(notice && keyboard) lv_obj_set_hidden(notice, !lv_obj_is_hidden(keyboard) ||
        lv_tabview_get_tab_active(tabview) == 2 ||
        (lv_tabview_get_tab_active(tabview) == 0 && !state.error && !state.history_error && state.active && state.config_ready));
}
static void tab_clicked(lv_event_t * e) {
    LV_UNUSED(e);
    close_activity();
    close_map_download();
    if(keyboard && !lv_obj_is_hidden(keyboard)) hide_keyboard();
}
static void update_composer(void) {
    size_t bytes = strlen(lv_textarea_get_text(input));
    lv_label_set_text_fmt(byte_label, "%u / 220 bytes", (unsigned)bytes);
    lv_obj_set_style_text_color(byte_label, lv_color_hex(bytes > MESH_TEXT_MAX ? RED : MUTED), 0);
    if(active_chat >= 0) snprintf(chats[active_chat].draft, sizeof(chats[active_chat].draft), "%s", lv_textarea_get_text(input));
    chat_list_dirty = true;
    update_send_button();
}
static void input_event(lv_event_t * e) {
    lv_obj_t * obj = lv_event_get_target_obj(e);
    lv_event_code_t code = lv_event_get_code(e);
    if(code == LV_EVENT_CLICKED) {
        /* Enter generates CLICKED too. A hardware keyboard must not summon the
         * touchscreen keyboard on every Enter/newline. Pointer clicks still do. */
        lv_indev_t * indev = lv_indev_active();
        if(indev && (lv_indev_get_type(indev) == LV_INDEV_TYPE_KEYPAD ||
                     lv_indev_get_type(indev) == LV_INDEV_TYPE_ENCODER)) return;
        if(lv_obj_get_group(obj) != group) lv_group_add_obj(group, obj);
        lv_group_focus_obj(obj);
        close_activity();
        close_map_download();
        uint32_t active_tab = lv_tabview_get_tab_active(tabview);
        bool was_adjusting = adjusting_tab_layout; adjusting_tab_layout = true;
        lv_keyboard_set_textarea(keyboard, obj); lv_obj_set_hidden(keyboard, false); layout(); lv_obj_scroll_to_view(obj, LV_ANIM_OFF);
        lv_tabview_set_active(tabview, active_tab, LV_ANIM_OFF);
        adjusting_tab_layout = was_adjusting;
    } else if(code == LV_EVENT_READY || code == LV_EVENT_CANCEL) hide_keyboard();
    if(obj == input && code == LV_EVENT_VALUE_CHANGED) {
        update_composer();
    }
    if(!radio_updating && code == LV_EVENT_VALUE_CHANGED &&
       (obj == host || obj == port || obj == node_name || obj == short_name ||
        obj == channel || obj == key || obj == slot || obj == frequency_offset || obj == frequency_override)) { radio_dirty = true; if(obj == slot || obj == frequency_offset || obj == frequency_override) update_frequency_label(); }
    if(obj == node_search && code == LV_EVENT_VALUE_CHANGED) {
        lv_obj_scroll_to_y(node_list, 0, LV_ANIM_OFF); node_list_dirty = true; render_nodes();
    }
    if(obj == contact_search && code == LV_EVENT_VALUE_CHANGED) {
        lv_obj_scroll_to_y(conversation_list, 0, LV_ANIM_OFF); chat_list_dirty = true; render_conversations();
    }
}
static void radio_dropdown_event(lv_event_t * e) {
    if(!radio_updating && lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) { radio_dirty = true; update_frequency_label(); }
}
static lv_obj_t * field(lv_obj_t * parent, const char * name, const char * value, unsigned length) {
    label(parent, name, MUTED);
    lv_obj_t * obj = lv_textarea_create(parent); lv_obj_set_width(obj, lv_pct(100));
    lv_textarea_set_one_line(obj, true); lv_textarea_set_max_length(obj, length); lv_textarea_set_text(obj, value);
    lv_obj_add_event_cb(obj, input_event, LV_EVENT_ALL, NULL); return obj;
}
static void stop_clicked(lv_event_t * e) { LV_UNUSED(e); auto_connect = false; reconnect_ticks = 0; mesh_backend_stop(backend); refresh(NULL); }
static void announce_clicked(lv_event_t * e) { LV_UNUSED(e); mesh_backend_announce(backend); refresh(NULL); }
static bool copy_field(char * out, size_t size, lv_obj_t * obj) {
    const char * text = lv_textarea_get_text(obj);
    if(strlen(text) >= size) return false;
    memcpy(out, text, strlen(text) + 1); return true;
}
static void connect_clicked(lv_event_t * e) {
    LV_UNUSED(e);
    mesh_config_t c; mesh_backend_config(backend, &c);
    auto_connect = true; reconnect_ticks = 0;
    mesh_backend_start(backend, &c);
    hide_keyboard(); refresh(NULL);
}
static void start_clicked(lv_event_t * e) {
    LV_UNUSED(e); reconnect_ticks = 0; mesh_config_t c; mesh_backend_config(backend, &c);
    mesh_snapshot_t current; mesh_backend_snapshot(backend, &current);
    /* Connecting must not validate or submit an unfinished settings draft. */
    if(!current.active) { connect_clicked(NULL); return; }
    if(!copy_field(c.host, sizeof(c.host), host)) {
        lv_label_set_text(notice, "Host name is too long."); return;
    }
    const char * text = lv_textarea_get_text(port);
    if(!*text || strspn(text, "0123456789") != strlen(text) || strlen(text) > 5) {
        lv_label_set_text(notice, "TCP port must be a number between 1 and 65535."); return;
    }
    c.port = (unsigned)strtoul(text, NULL, 10);
    if(!copy_field(c.name, sizeof(c.name), node_name) || !copy_field(c.short_name, sizeof(c.short_name), short_name) ||
       !copy_field(c.channel, sizeof(c.channel), channel) || !copy_field(c.key, sizeof(c.key), key) || !copy_field(c.host, sizeof(c.host), host)) {
        lv_label_set_text(notice, "Configuration field is too long."); return;
    }
    c.region = region_value(lv_dropdown_get_selected(region));
    c.modem_preset = lv_dropdown_get_selected(modem_preset);
    char * end;
    const char * offset_text = lv_textarea_get_text(frequency_offset);
    c.frequency_offset = strtof(offset_text, &end);
    if(end == offset_text || *end || !isfinite(c.frequency_offset)) {
        lv_label_set_text(notice, "Enter a valid frequency offset."); return;
    }
    const char * override_text = lv_textarea_get_text(frequency_override);
    c.override_frequency = strtof(override_text, &end);
    if(end == override_text || *end || !isfinite(c.override_frequency)) {
        lv_label_set_text(notice, "Enter a valid frequency override."); return;
    }
    c.role = role_value(lv_dropdown_get_selected(role));
    c.power = (int)lv_dropdown_get_selected(power); /* 0 means daemon legal maximum. */
    c.hops = lv_dropdown_get_selected(hops);
    c.tx_enabled = lv_dropdown_get_selected(tx_enabled) == 0;
    const char * slot_text = lv_textarea_get_text(slot);
    if(!*slot_text || strspn(slot_text, "0123456789") != strlen(slot_text) || strlen(slot_text) > 3) {
        lv_label_set_text(notice, "Channel number must be between 0 and 255."); return;
    }
    c.slot = (unsigned)strtoul(slot_text, NULL, 10);
    if(c.slot > 255) { lv_label_set_text(notice, "Channel number must be between 0 and 255."); return; }
    bool ok = mesh_backend_apply_config(backend, &c);
    if(ok) {
        auto_connect = true;
        hide_keyboard();
        if(current.active) radio_dirty = false;
        radio_loaded = false;
    }
    refresh(NULL);
}
static const mesh_node_t * find_node(uint32_t id) {
    for(size_t i = 0; i < state.node_count; ++i) if(state.nodes[i].id == id) return &state.nodes[i];
    return NULL;
}
static void chat_name(const mesh_chat_t * chat, char * text, size_t size) {
    if(chat->peer == MESH_BROADCAST_NODE) {
        const char * name = state.channels[chat->channel].name;
        if(*name) snprintf(text, size, "%s", name);
        else snprintf(text, size, "Channel %u", chat->channel);
    } else {
        const mesh_node_t * node = find_node(chat->peer);
        if(node && node->name[0]) snprintf(text, size, "%s", node->name);
        else snprintf(text, size, "!%08lx", (unsigned long)chat->peer);
    }
}
static int ensure_chat(uint32_t peer, unsigned channel_index) {
    if(!peer || (peer == MESH_BROADCAST_NODE && channel_index >= MESH_CHANNELS_MAX)) return -1;
    if(peer != MESH_BROADCAST_NODE) channel_index = 0;
    for(size_t i = 0; i < chat_count; ++i)
        if(chats[i].peer == peer && chats[i].channel == channel_index) return (int)i;
    if(chat_count == MESH_CHATS_MAX) {
        /* Reuse only empty, inactive conversations; never discard a draft. */
        for(size_t i = 0; i < chat_count; ++i) {
            if((int)i == active_chat || chats[i].draft[0] || mesh_chat_latest(&chats[i], &state)) continue;
            if(chats[i].peer != MESH_BROADCAST_NODE && find_node(chats[i].peer)) continue;
            if(chats[i].peer == MESH_BROADCAST_NODE && state.channels[chats[i].channel].enabled) continue;
            memset(&chats[i], 0, sizeof(chats[i]));
            chats[i].peer = peer; chats[i].channel = channel_index;
            chat_list_dirty = true;
            return (int)i;
        }
        return -1;
    }
    chats[chat_count].peer = peer; chats[chat_count].channel = channel_index;
    chat_list_dirty = true;
    return (int)chat_count++;
}
static void sync_chats(void) {
    if(state.config_ready && state.channels[state.primary_channel].enabled)
        ensure_chat(MESH_BROADCAST_NODE, state.primary_channel);
    for(unsigned i = 0; i < MESH_CHANNELS_MAX; ++i)
        if(state.channels[i].enabled) ensure_chat(MESH_BROADCAST_NODE, i);
    for(size_t i = 0; i < state.message_count; ++i) {
        const mesh_message_t * message = &state.messages[i];
        ensure_chat(mesh_message_peer(message), message->channel);
        /* A received channel message already identifies a contact. NodeInfo
         * can arrive later; its absence must not prevent a direct reply. */
        if(message->delivery == MESH_RECEIVED && message->from != state.self &&
           message->from != MESH_BROADCAST_NODE)
            ensure_chat(message->from, 0);
    }
    for(size_t i = 0; i < state.node_count; ++i)
        if(state.nodes[i].id != state.self && state.nodes[i].id != MESH_BROADCAST_NODE)
            ensure_chat(state.nodes[i].id, 0);
}
static void mark_chat_read(void) {
    if(chat_actions_overlay && !lv_obj_is_hidden(chat_actions_overlay)) return;
    if(active_chat >= 0 && !rendering_messages && !messages_dirty && tabview &&
       lv_tabview_get_tab_active(tabview) == 0 && !lv_obj_is_hidden(chat_thread) &&
       lv_obj_get_scroll_bottom(log_list) < 24 && chats[active_chat].read_sequence != state.message_sequence) {
        chats[active_chat].read_sequence = state.message_sequence;
        mesh_backend_mark_read(backend, chats[active_chat].peer, chats[active_chat].channel, state.message_sequence);
        chat_list_dirty = true;
        update_chat_categories();
    }
}
static void messages_scrolled(lv_event_t * e) {
    LV_UNUSED(e);
    if(!rendering_messages && !messages_dirty && active_chat >= 0 && lv_tabview_get_tab_active(tabview) == 0)
        follow_messages = lv_obj_get_scroll_bottom(log_list) < 24;
    mark_chat_read();
}
static void update_send_button(void) {
    if(!send_button || !input) return;
    size_t bytes = strlen(lv_textarea_get_text(input));
    bool saving = state.config_status == MESH_CONFIG_SAVING || state.config_status == MESH_CONFIG_VERIFYING;
    enabled(send_button, active_chat >= 0 && bytes > 0 && bytes <= MESH_TEXT_MAX &&
            state.active && state.config_ready && !state.busy && !saving &&
            (chats[active_chat].peer == MESH_BROADCAST_NODE ? state.channels[chats[active_chat].channel].enabled :
             chats[active_chat].peer != state.self));
}
static void update_chat_header(void) {
    if(active_chat < 0) return;
    const mesh_chat_t * chat = &chats[active_chat];
    char name[64], detail[112], avatar[8];
    chat_name(chat, name, sizeof(name)); lv_label_set_text(chat_title, name);
    if(chat->peer == MESH_BROADCAST_NODE) {
        snprintf(detail, sizeof(detail), "Channel %u | %s", chat->channel,
                 state.channels[chat->channel].enabled ? "Group conversation" : "Channel unavailable");
        snprintf(avatar, sizeof(avatar), "%u", chat->channel);
    } else {
        const mesh_node_t * node = find_node(chat->peer);
        const mesh_node_t * local = find_node(state.self);
        const char * key_status = node && node->has_public_key ? "Peer key available" : "Checking peer key...";
        for(size_t i = 0; i < state.key_exchange_count; ++i) {
            if(state.key_exchanges[i].peer != chat->peer) continue;
            switch(state.key_exchanges[i].status) {
                case MESH_KEY_CHECKING: key_status = "Checking peer key..."; break;
                case MESH_KEY_WAITING: key_status = "Getting peer key..."; break;
                case MESH_KEY_READY: key_status = "Peer key available"; break;
                case MESH_KEY_TIMEOUT: key_status = "Peer key unavailable"; break;
            }
        }
        if(local && local->is_licensed) key_status = "Direct / licensed mode";
        if(!state.active) key_status = "Direct / offline";
        else if(!state.config_ready) key_status = "Reading device settings...";
        snprintf(detail, sizeof(detail), "!%08lx | %s", (unsigned long)chat->peer, key_status);
        if(node && node->short_name[0]) snprintf(avatar, sizeof(avatar), "%s", node->short_name);
        else snprintf(avatar, sizeof(avatar), "%04lx", (unsigned long)(chat->peer & 0xffff));
    }
    lv_label_set_text(channel_label, detail); lv_label_set_text(chat_avatar, avatar);
    lv_obj_set_style_radius(chat_avatar, chat->peer == MESH_BROADCAST_NODE ? 16 : LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(chat_avatar, lv_color_hex(chat->peer == MESH_BROADCAST_NODE ? SOFT : node_color(chat->peer)), 0);
    lv_textarea_set_placeholder_text(input, chat->peer == MESH_BROADCAST_NODE ? "Message this channel..." : "Direct message...");
}
static void chat_actions_cancel(lv_event_t * e) { LV_UNUSED(e); close_chat_actions(); }
static void chat_actions_background(lv_event_t * e) {
    if(lv_event_get_target_obj(e) == chat_actions_overlay) close_chat_actions();
}
static void update_chat_clear_result(void) {
    if(!clear_chat_result || !chat_actions_overlay || lv_obj_is_hidden(chat_actions_overlay)) return;
    int status = state.history_saved_revision >= clear_chat_save_revision ? 2 : state.history_error ? 1 : 0;
    if(status == clear_chat_save_status) return;
    clear_chat_save_status = status;
    lv_label_set_text(chat_clear_title, status == 2 ? "Chat cleared" : status == 1 ? "Changes not saved" : "Saving changes...");
    if(status == 1)
        lv_label_set_text(chat_clear_text, "Not saved yet. Check available storage; the app will retry.\nOld records may return if saving fails.");
    else lv_label_set_text_fmt(chat_clear_text, "Removed %u messages.\nKept %u pending messages.%s",
        (unsigned)clear_chat_removed, (unsigned)clear_chat_pending, status == 0 ? "\nSaving to this device..." : "");
}
static void chat_clear_prompt(lv_event_t * e) {
    LV_UNUSED(e);
    if(!chat_actions_overlay || lv_obj_is_hidden(chat_actions_overlay) || lv_obj_is_hidden(chat_menu)) return;
    clear_chat_confirming = true; clear_chat_result = false;
    lv_obj_set_hidden(chat_menu, true); lv_obj_set_hidden(chat_clear_panel, false);
    lv_label_set_text(chat_clear_title, "Clear this chat?");
    lv_label_set_text(chat_clear_text, "Remove this chat's history from this device? Pending sends and new arrivals are kept.");
    lv_label_set_text(lv_obj_get_child(chat_clear_cancel, 0), "Cancel");
    lv_obj_set_hidden(chat_clear_confirm, false);
    keyboard_sync_focus(); lv_group_focus_obj(chat_clear_cancel);
}
static void chat_clear_clicked(lv_event_t * e) {
    LV_UNUSED(e);
    if(!clear_chat_confirming || lv_obj_is_hidden(chat_actions_overlay) || lv_obj_is_hidden(chat_clear_panel)) return;
    clear_chat_confirming = false;
    size_t removed = 0, pending = 0;
    bool cleared = mesh_backend_clear_chat(backend, clear_chat_peer, clear_chat_channel,
        clear_chat_sequence, clear_chat_generation, &removed, &pending);
    if(cleared) {
        chat_visible_limit = CHAT_PAGE_SIZE; history_prepend_pending = false;
        messages_dirty = chat_list_dirty = true; follow_messages = true;
    }
    refresh(NULL);
    if(lv_obj_is_hidden(chat_actions_overlay)) return; // Endpoint/navigation changed during confirmation.
    if(cleared) {
        clear_chat_removed = removed; clear_chat_pending = pending;
        clear_chat_save_revision = removed ? state.history_revision : state.history_saved_revision;
        clear_chat_save_status = -1; clear_chat_result = true;
        update_chat_clear_result();
    } else {
        lv_label_set_text(chat_clear_title, "Could not clear chat");
        lv_label_set_text(chat_clear_text, state.message);
    }
    lv_obj_set_hidden(chat_clear_confirm, true);
    lv_label_set_text(lv_obj_get_child(chat_clear_cancel, 0), "Done");
    keyboard_sync_focus(); lv_group_focus_obj(chat_clear_cancel);
}
static void chat_options_clicked(lv_event_t * e) {
    LV_UNUSED(e);
    close_activity(); close_map_download(); hide_keyboard(); refresh(NULL);
    if(active_chat < 0 || lv_tabview_get_tab_active(tabview) != 0) return;
    const mesh_chat_t * chat = &chats[active_chat];
    clear_chat_peer = chat->peer; clear_chat_channel = chat->channel;
    clear_chat_sequence = state.message_sequence; clear_chat_generation = state.history_generation;
    clear_chat_confirming = false; clear_chat_result = false;
    char name[64]; chat_name(chat, name, sizeof(name));
    if(chat->peer == MESH_BROADCAST_NODE)
        lv_label_set_text_fmt(chat_clear_target, "%s\nChannel %u", name, chat->channel);
    else lv_label_set_text_fmt(chat_clear_target, "%s\n!%08lx", name, (unsigned long)chat->peer);
    enabled(chat_menu_clear, mesh_chat_latest(chat, &state) != NULL);
    lv_obj_set_hidden(chat_clear_panel, true); lv_obj_set_hidden(chat_menu, false);
    lv_obj_set_hidden(chat_actions_overlay, false); lv_obj_move_foreground(chat_actions_overlay);
    keyboard_sync_focus(); lv_group_focus_obj(chat_menu_cancel);
}
static void send_clicked(lv_event_t * e) {
    LV_UNUSED(e);
    if(active_chat < 0) return;
    mesh_chat_t * chat = &chats[active_chat];
    unsigned channel_index = chat->peer == MESH_BROADCAST_NODE ? chat->channel : state.primary_channel;
    if(mesh_backend_send_on_channel(backend, lv_textarea_get_text(input), chat->peer, channel_index)) {
        /* This LVGL version doesn't emit VALUE_CHANGED for set_text(""). */
        lv_textarea_set_text(input, ""); update_composer(); hide_keyboard();
        follow_messages = true;
        lv_obj_scroll_to_y(log_list, LV_COORD_MAX, LV_ANIM_OFF);
    }
    refresh(NULL);
}
static void earlier_messages_clicked(lv_event_t * e) {
    LV_UNUSED(e);
    if(chat_visible_limit < MESH_MESSAGES_MAX) chat_visible_limit += CHAT_PAGE_SIZE;
    history_prepend_pending = true;
    follow_messages = false;
    messages_dirty = true; // Rebuild after the button's click event has completed.
}
static void render_messages(void) {
    if(active_chat < 0) return;
    if(defer_content_rebuild(log_list)) { messages_dirty = true; return; }
    rendering_messages = true;
    int32_t y = lv_obj_get_scroll_y(log_list);
    int32_t old_extent = y + lv_obj_get_scroll_bottom(log_list);
    /* A hidden tab can change viewport height. Keep the reader's last visible
     * position instead of treating that resize as scrolling up. */
    bool bottom = follow_messages;
    lv_obj_clean(log_list);
    const mesh_chat_t * chat = &chats[active_chat];
    size_t total = 0;
    for(size_t i = 0; i < state.message_count; ++i)
        if(mesh_chat_contains(chat, &state.messages[i])) ++total;
    size_t skip = total > chat_visible_limit ? total - chat_visible_limit : 0;
    if(skip) {
        lv_obj_t * earlier = button(log_list, "Earlier messages", earlier_messages_clicked, NULL);
        lv_obj_set_flex_grow(earlier, 0);
        lv_obj_set_width(earlier, lv_pct(100));
    }
    size_t visible = 0;
    char last_day[24] = "";
    for(size_t i = 0; i < state.message_count; ++i) {
        const mesh_message_t * m = &state.messages[i];
        if(!mesh_chat_contains(chat, m)) continue;
        if(skip) { --skip; continue; }
        ++visible;
        bool incoming = m->delivery == MESH_RECEIVED;
        time_t stamp = m->timestamp; struct tm * local = localtime(&stamp);
        char day[24] = "", time_text[16] = "--:--";
        if(local) { strftime(day, sizeof(day), "%Y-%m-%d", local); strftime(time_text, sizeof(time_text), "%H:%M", local); }
        if(strcmp(day, last_day)) {
            lv_obj_t * date = label(log_list, day, MUTED);
            lv_obj_set_style_text_align(date, LV_TEXT_ALIGN_CENTER, 0);
            snprintf(last_day, sizeof(last_day), "%s", day);
        }
        lv_obj_t * line = row(log_list);
        lv_obj_set_flex_align(line, incoming ? LV_FLEX_ALIGN_START : LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_t * bubble = panel(line); lv_obj_set_size(bubble, lv_pct(88), LV_SIZE_CONTENT); lv_obj_set_scrollable(bubble, false);
        lv_obj_set_style_bg_color(bubble, lv_color_hex(incoming ? PAPER : SOFT), 0);
        lv_obj_set_style_pad_all(bubble, 10, 0); lv_obj_set_style_pad_row(bubble, 5, 0);
        if(incoming && chat->peer == MESH_BROADCAST_NODE) {
            char name[48]; const mesh_node_t * node = find_node(m->from);
            if(node && node->name[0]) snprintf(name, sizeof(name), "%s", node->name);
            else snprintf(name, sizeof(name), "!%08lx", (unsigned long)m->from);
            label(bubble, name, GREEN);
        }
        label(bubble, m->text, INK);
        char caption[112];
        if(incoming) snprintf(caption, sizeof(caption), "%s", time_text);
        else {
            const char * delivery = "Stopped / failed";
            char failure[64];
            switch(m->delivery) {
                case MESH_QUEUED: delivery = "Queued"; break;
                case MESH_SENT: delivery = m->to == MESH_BROADCAST_NODE ?
                    "Broadcast accepted / waiting for mesh relay" : "Accepted / delivery unconfirmed"; break;
                case MESH_ACKNOWLEDGED: delivery = m->to == MESH_BROADCAST_NODE ?
                    "Mesh relay acknowledged" : "Peer acknowledged"; break;
                case MESH_WAITING_KEY: delivery = "Getting peer key / not sent yet"; break;
                case MESH_NOT_SENT: delivery = "Not sent / retry when ready"; break;
                case MESH_UNCONFIRMED: delivery = "No response / delivery unknown"; break;
                case MESH_FAILED:
                    if(m->routing_error == 39) delivery = "Failed / peer public key missing";
                    else if(m->routing_error == 35) delivery = "Failed / peer cannot decrypt";
                    else if(m->routing_error == 5) delivery = "Unconfirmed / retry limit reached";
                    else if(m->routing_error) {
                        snprintf(failure, sizeof(failure), "Failed / routing error %lu", (unsigned long)m->routing_error);
                        delivery = failure;
                    }
                    break;
                default: break;
            }
            snprintf(caption, sizeof(caption), "%s  %s", time_text, delivery);
        }
        lv_obj_t * status = label(bubble, caption, m->delivery == MESH_FAILED || m->delivery == MESH_UNCONFIRMED ||
                                 m->delivery == MESH_NOT_SENT ? RED : MUTED);
        lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_RIGHT, 0);
    }
    if(!visible) {
        lv_obj_t * title = label(log_list, chat->peer == MESH_BROADCAST_NODE ? "Channel conversation" : "Direct conversation", GREEN);
        lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t * hint = label(log_list, chat->peer == MESH_BROADCAST_NODE ?
            "Messages are shared with nodes on this channel." : "Messages here are addressed to this node only.", MUTED);
        lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_update_layout(log_list);
    if(history_prepend_pending) {
        y += lv_obj_get_scroll_y(log_list) + lv_obj_get_scroll_bottom(log_list) - old_extent;
        history_prepend_pending = false;
    }
    lv_obj_scroll_to_y(log_list, bottom ? LV_COORD_MAX : y, LV_ANIM_OFF);
    messages_dirty = false; rendering_messages = false;
    if(bottom) mark_chat_read();
}
static void save_chat_list_scroll(void) {
    if(chat_section != CHAT_HOME && !lv_obj_is_hidden(chat_list_page))
        chat_list_scroll[chat_section == CHAT_DIRECT] = lv_obj_get_scroll_y(conversation_list);
}
static void show_chat_section(chat_section_t section) {
    if(section < CHAT_HOME || section > CHAT_DIRECT) return;
    close_chat_actions();
    save_chat_list_scroll(); hide_keyboard(); active_chat = -1; chat_section = section;
    mesh_backend_prepare_peer(backend, 0);
    /* A category is always inside Chat. Cancel an earlier focus/scroll
     * animation before changing its contents so it cannot land on Nodes. */
    lv_obj_stop_scroll_anim(lv_tabview_get_content(tabview));
    lv_tabview_set_active(tabview, 0, LV_ANIM_OFF);
    lv_obj_set_hidden(chat_thread, true);
    lv_obj_set_hidden(chat_home, section != CHAT_HOME);
    lv_obj_set_hidden(chat_list_page, section == CHAT_HOME);
    lv_label_set_text(chat_list_title, section == CHAT_CHANNELS ? "Channels" : "Contacts");
    lv_obj_set_hidden(contact_search, section != CHAT_DIRECT);
    chat_list_dirty = true;
    render_conversations();
    if(section != CHAT_HOME) lv_obj_scroll_to_y(conversation_list, chat_list_scroll[section == CHAT_DIRECT], LV_ANIM_OFF);
}
static void chat_category_clicked(lv_event_t * e) {
    show_chat_section((chat_section_t)(uintptr_t)lv_event_get_user_data(e));
}
static void open_chat(int index) {
    if(index < 0 || (size_t)index >= chat_count) return;
    close_chat_actions();
    save_chat_list_scroll(); hide_keyboard(); active_chat = index; follow_messages = true;
    chat_visible_limit = CHAT_PAGE_SIZE; history_prepend_pending = false;
    mesh_backend_prepare_peer(backend, chats[index].peer == MESH_BROADCAST_NODE ? 0 : chats[index].peer);
    chat_section = chats[index].peer == MESH_BROADCAST_NODE ? CHAT_CHANNELS : CHAT_DIRECT;
    lv_obj_set_hidden(chat_home, true); lv_obj_set_hidden(chat_list_page, true); lv_obj_set_hidden(chat_thread, false);
    lv_textarea_set_text(input, chats[index].draft); update_composer();
    update_chat_header(); lv_tabview_set_active(tabview, 0, LV_ANIM_OFF);
    render_messages(); lv_obj_scroll_to_y(log_list, LV_COORD_MAX, LV_ANIM_OFF); mark_chat_read();
    refresh(NULL);
}
static void conversation_clicked(lv_event_t * e) {
    /* Cache slots can be reused during device sync. A channel keeps its own
     * identity even if the row is awaiting a deferred redraw. */
    unsigned channel_index = (unsigned)(uintptr_t)lv_event_get_user_data(e);
    open_chat(ensure_chat(MESH_BROADCAST_NODE, channel_index));
}
static void chats_back(lv_event_t * e) {
    LV_UNUSED(e); show_chat_section(active_chat >= 0 ? chat_section : CHAT_HOME);
}
static void open_node_chat(lv_event_t * e) {
    uint32_t id = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    if(id && id != state.self && id != MESH_BROADCAST_NODE) open_chat(ensure_chat(id, 0));
}
static void bubble_clicks(lv_obj_t * parent) {
    for(uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
        lv_obj_t * child = lv_obj_get_child(parent, (int32_t)i);
        lv_obj_set_event_bubble(child, true); bubble_clicks(child);
    }
}
static bool chat_is_listed(const mesh_chat_t * chat) {
    if(chat->peer == state.self) return false;
    return chat->peer != MESH_BROADCAST_NODE || !state.config_ready || state.channels[chat->channel].enabled ||
           mesh_chat_latest(chat, &state) || chat->draft[0];
}
static void update_chat_categories(void) {
    unsigned counts[2] = {0}, unread[2] = {0};
    for(size_t i = 0; i < chat_count; ++i) {
        if(!chat_is_listed(&chats[i])) continue;
        unsigned category = chats[i].peer != MESH_BROADCAST_NODE;
        ++counts[category]; unread[category] += mesh_chat_unread(&chats[i], &state);
    }
    for(unsigned i = 0; i < 2; ++i) {
        lv_label_set_text_fmt(chat_category_counts[i], "%u %s", counts[i], i ? "contacts" : "channels");
        lv_label_set_text_fmt(chat_category_badges[i], "%u", unread[i]);
        lv_obj_set_hidden(chat_category_badges[i], !unread[i]);
    }
}
static void create_chat_category(lv_obj_t * parent, unsigned index, const char * title, const char * symbol) {
    lv_obj_t * entry = lv_button_create(parent); chat_category_buttons[index] = entry;
    lv_obj_set_size(entry, lv_pct(100), LV_SIZE_CONTENT); lv_obj_set_style_min_height(entry, 84, 0);
    lv_obj_set_style_pad_all(entry, 12, 0); lv_obj_set_style_pad_column(entry, 12, 0);
    lv_obj_set_style_bg_color(entry, lv_color_hex(PAPER), 0); lv_obj_set_style_shadow_width(entry, 0, 0);
    lv_obj_set_style_radius(entry, 0, 0); lv_obj_set_style_border_color(entry, lv_color_hex(LINE), 0);
    lv_obj_set_style_border_width(entry, index ? 0 : 1, 0); lv_obj_set_style_border_side(entry, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_flex_flow(entry, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(entry, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(entry, chat_category_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)(index ? CHAT_DIRECT : CHAT_CHANNELS));
    lv_obj_t * icon = label(entry, symbol, GREEN); lv_obj_set_size(icon, 44, 44);
    lv_obj_set_style_bg_color(icon, lv_color_hex(SOFT), 0); lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(icon, 14, 0); lv_obj_set_style_pad_top(icon, 13, 0);
    lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t * info = form_column(entry);
    lv_obj_t * heading = label(info, title, INK); lv_obj_set_style_text_font(heading, &lv_font_montserrat_20, 0);
    chat_category_counts[index] = label(info, "", MUTED);
    lv_obj_t * badge = label(entry, "", PAPER); chat_category_badges[index] = badge;
    lv_obj_set_size(badge, 30, LV_SIZE_CONTENT); lv_obj_set_style_pad_ver(badge, 4, 0);
    lv_obj_set_style_text_align(badge, LV_TEXT_ALIGN_CENTER, 0); lv_obj_set_style_radius(badge, 12, 0);
    lv_obj_set_style_bg_color(badge, lv_color_hex(GREEN), 0); lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_t * arrow = label(entry, LV_SYMBOL_RIGHT, MUTED); lv_obj_set_width(arrow, 10);
    bubble_clicks(entry);
}
static void render_conversations(void) {
    sync_chats(); update_chat_categories();
    if(active_chat >= 0 || lv_tabview_get_tab_active(tabview) != 0) return;
    if(defer_content_rebuild(conversation_list)) { chat_list_dirty = true; return; }
    chat_list_dirty = false;
    if(chat_section == CHAT_HOME) return;
    int32_t y = lv_obj_get_scroll_y(conversation_list);
    lv_obj_clean(conversation_list);
    /* Channels use their configured index; direct conversations use recent activity. */
    size_t order[MESH_CHATS_MAX], count = 0;
    const char * query = chat_section == CHAT_DIRECT ? lv_textarea_get_text(contact_search) : "";
    unsigned total = 0;
    for(size_t i = 0; i < chat_count; ++i) {
        const mesh_chat_t * chat = &chats[i];
        if(!chat_is_listed(chat)) continue;
        if((chat->peer == MESH_BROADCAST_NODE) != (chat_section == CHAT_CHANNELS)) continue;
        ++total;
        if(*query) {
            char name[64], id[16]; chat_name(chat, name, sizeof(name));
            snprintf(id, sizeof(id), "!%08lx", (unsigned long)chat->peer);
            const mesh_node_t * node = find_node(chat->peer);
            if(!text_contains(name, query) && !text_contains(id, query) &&
               (!node || !text_contains(node->short_name, query))) continue;
        }
        order[count++] = i;
    }
    for(size_t i = 1; i < count; ++i) {
        size_t value = order[i], j = i;
        const mesh_message_t * latest = mesh_chat_latest(&chats[value], &state);
        while(j) {
            const mesh_chat_t * left = &chats[order[j - 1]], * right = &chats[value];
            const mesh_message_t * older = mesh_chat_latest(left, &state);
            bool before = right->peer == MESH_BROADCAST_NODE ?
                (left->peer != MESH_BROADCAST_NODE || right->channel < left->channel) :
                (left->peer != MESH_BROADCAST_NODE && latest && (!older || latest->sequence > older->sequence));
            if(!before) break;
            order[j] = order[j - 1]; --j;
        }
        order[j] = value;
    }
    for(size_t i = 0; i < count; ++i) {
        size_t index = order[i]; const mesh_chat_t * chat = &chats[index];
        const mesh_message_t * latest = mesh_chat_latest(chat, &state);
        unsigned unread = mesh_chat_unread(chat, &state);
        lv_obj_t * card = lv_button_create(conversation_list);
        lv_obj_set_size(card, lv_pct(100), LV_SIZE_CONTENT); lv_obj_set_style_min_height(card, 94, 0);
        lv_obj_set_style_pad_all(card, 12, 0); lv_obj_set_style_pad_column(card, 12, 0);
        lv_obj_set_style_radius(card, 0, 0); lv_obj_set_style_shadow_width(card, 0, 0);
        lv_obj_set_style_border_width(card, 1, 0); lv_obj_set_style_border_side(card, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(LINE), 0);
        lv_obj_set_style_bg_color(card, lv_color_hex(unread ? SOFT : PAPER), 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW); lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        if(chat->peer == MESH_BROADCAST_NODE)
            lv_obj_add_event_cb(card, conversation_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)chat->channel);
        else lv_obj_add_event_cb(card, open_node_chat, LV_EVENT_CLICKED, (void *)(uintptr_t)chat->peer);
        lv_obj_t * avatar = label(card, "#", GREEN); lv_obj_set_size(avatar, 52, 52);
        lv_obj_set_style_bg_color(avatar, lv_color_hex(chat->peer == MESH_BROADCAST_NODE ? LINE : node_color(chat->peer)), 0); lv_obj_set_style_bg_opa(avatar, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(avatar, chat->peer == MESH_BROADCAST_NODE ? 16 : LV_RADIUS_CIRCLE, 0); lv_obj_set_style_text_align(avatar, LV_TEXT_ALIGN_CENTER, 0); lv_obj_set_style_pad_top(avatar, 16, 0);
        if(chat->peer == MESH_BROADCAST_NODE) lv_label_set_text_fmt(avatar, "%u", chat->channel);
        else {
            const mesh_node_t * node = find_node(chat->peer);
            if(node && node->short_name[0]) lv_label_set_text(avatar, node->short_name);
            else lv_label_set_text_fmt(avatar, "%04lx", (unsigned long)(chat->peer & 0xffff));
        }
        lv_obj_t * info = form_column(card); char name[64], text[288];
        chat_name(chat, name, sizeof(name)); lv_obj_t * title = label(info, name, INK); lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
        if(chat->peer == MESH_BROADCAST_NODE) snprintf(text, sizeof(text), "Channel %u", chat->channel);
        else snprintf(text, sizeof(text), "Direct | !%08lx", (unsigned long)chat->peer);
        label(info, text, MUTED);
        if(chat->draft[0]) snprintf(text, sizeof(text), "Draft: %s", chat->draft);
        else if(latest) snprintf(text, sizeof(text), "%s%s", latest->delivery == MESH_RECEIVED ? "" : "You: ", latest->text);
        else snprintf(text, sizeof(text), "No messages yet");
        lv_obj_t * preview = label(info, text, chat->draft[0] ? GREEN : MUTED); lv_label_set_long_mode(preview, LV_LABEL_LONG_DOT);
        lv_obj_t * trailing = lv_obj_create(card); plain(trailing); lv_obj_set_size(trailing, 46, LV_SIZE_CONTENT); lv_obj_set_flex_flow(trailing, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(trailing, 8, 0);
        if(latest) { time_t stamp = latest->timestamp; struct tm * local = localtime(&stamp); if(local) { strftime(text, sizeof(text), "%H:%M", local); label(trailing, text, MUTED); } }
        if(unread) {
            snprintf(text, sizeof(text), "%u", unread); lv_obj_t * badge = label(trailing, text, PAPER);
            lv_obj_set_style_text_align(badge, LV_TEXT_ALIGN_CENTER, 0); lv_obj_set_style_radius(badge, 10, 0);
            lv_obj_set_style_bg_color(badge, lv_color_hex(GREEN), 0); lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
        }
        else { lv_obj_t * arrow = label(trailing, LV_SYMBOL_RIGHT, MUTED); lv_obj_set_style_text_align(arrow, LV_TEXT_ALIGN_RIGHT, 0); }
    }
    for(uint32_t i = 0; i < lv_obj_get_child_count(conversation_list); ++i) bubble_clicks(lv_obj_get_child(conversation_list, (int32_t)i));
    if(chat_section == CHAT_DIRECT) lv_label_set_text_fmt(chat_list_title, "Contacts (%u)", total);
    if(!count) label(conversation_list, *query ? "No matching contacts." : chat_section == CHAT_CHANNELS ?
        "Channels appear after device settings are loaded." : "Contacts appear when nodes are received.", MUTED);
    lv_obj_update_layout(conversation_list); lv_obj_scroll_to_y(conversation_list, y, LV_ANIM_OFF);
}
static const char * node_role_text(unsigned role) {
    static const char * roles[] = {"Client", "Client Mute", "Router", "Router Client", "Repeater", "Tracker", "Sensor", "TAK", "Client Hidden", "Lost and Found", "TAK Tracker", "Router Late", "Client Base"};
    return role < sizeof(roles) / sizeof(roles[0]) ? roles[role] : "Unknown role";
}
static bool text_contains(const char * text, const char * query) {
    if(!query || !*query) return true;
    for(; *text; ++text) {
        const char * a = text, * b = query;
        while(*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { ++a; ++b; }
        if(!*b) return true;
    }
    return false;
}
static uint32_t node_color(uint32_t id) {
    static const uint32_t colors[] = {0xD7EBDD, 0xDCE8F3, 0xF3E3C2, 0xE9DDF0, 0xE5E8CF, 0xDDE9E8};
    return colors[id % (sizeof(colors) / sizeof(colors[0]))];
}
static void node_signal_text(const mesh_node_t * node, char * text, size_t capacity) {
    if(node->id == state.self) {
        snprintf(text, capacity, "This device");
        return;
    }
    char rssi[24] = "--", snr[24] = "--";
    if(node->has_rssi) snprintf(rssi, sizeof(rssi), "%.0f dBm", (double)node->rssi);
    if(node->has_snr) snprintf(snr, sizeof(snr), "%.1f dB", (double)node->snr);
    snprintf(text, capacity, "RSSI %s  |  SNR %s", rssi, snr);
}
static void node_heard_text(const mesh_node_t * node, char * text, size_t capacity) {
    snprintf(text, capacity, "Unknown");
    if(!node->last_heard) return;
    time_t stamp = node->last_heard;
    struct tm * local = localtime(&stamp);
    if(local) strftime(text, capacity, "%Y-%m-%d %H:%M", local);
}
static void node_battery_text(const mesh_node_t * node, char * text, size_t capacity) {
    if(node->battery == 101) snprintf(text, capacity, "External power");
    else if(node->battery >= 0 && node->battery <= 100) snprintf(text, capacity, "%d%%", node->battery);
    else snprintf(text, capacity, "Unknown");
}
static void render_node_detail(void) {
    node_detail_dirty = false;
    const mesh_node_t * n = find_node(selected_node);
    char id[16]; snprintf(id, sizeof(id), "!%08lx", (unsigned long)selected_node);
    lv_label_set_text(node_detail_title, n && n->name[0] ? n->name : id);
    lv_label_set_text(node_detail_avatar, n && n->short_name[0] ? n->short_name : id + 5);
    lv_obj_set_style_bg_color(node_detail_avatar, lv_color_hex(node_color(selected_node)), 0);
    lv_obj_set_hidden(node_message_button, !n || selected_node == state.self);
    lv_label_set_text(node_detail_hint, !n ? "Node is not in the current device list." :
        !state.active ? "Disconnected - showing last received data." : selected_node == state.self ? "This device" : "Last received node information");
    if(!n) {
        for(unsigned i = 0; i < NODE_FIELDS; ++i) lv_label_set_text(node_values[i], "--");
        lv_label_set_text(node_values[NODE_ID], id);
        for(unsigned i = 0; i < NODE_SECTIONS; ++i) lv_label_set_text(node_section_hints[i], "Unavailable");
        return;
    }
    lv_label_set_text(node_values[NODE_ID], id);
    lv_label_set_text_fmt(node_values[NODE_NUMBER], "%lu", (unsigned long)n->id);
    lv_label_set_text(node_values[NODE_SHORT], n->short_name[0] ? n->short_name : "--");
    lv_label_set_text(node_values[NODE_ROLE], node_role_text(n->role));
    char text[48]; node_heard_text(n, text, sizeof(text)); lv_label_set_text(node_values[NODE_HEARD], text);
    if(state.active && selected_node != state.self) lv_label_set_text_fmt(node_detail_hint, "Last heard: %s", text);
    lv_label_set_text_fmt(node_values[NODE_CHANNEL], "%u", n->channel);
    if(n->has_hops && n->id != state.self) lv_label_set_text_fmt(node_values[NODE_HOPS], "%u", n->hops_away);
    else lv_label_set_text(node_values[NODE_HOPS], "--");
    if(n->has_rssi && n->id != state.self) lv_label_set_text_fmt(node_values[NODE_RSSI], "%.0f dBm", (double)n->rssi);
    else lv_label_set_text(node_values[NODE_RSSI], "--");
    if(n->has_snr && n->id != state.self) lv_label_set_text_fmt(node_values[NODE_SNR], "%.1f dB", (double)n->snr);
    else lv_label_set_text(node_values[NODE_SNR], "--");
    lv_label_set_text(node_values[NODE_SOURCE], n->id == state.self ? "This device" : n->via_mqtt ? "MQTT" : "Mesh");
    if(n->has_hops && n->id != state.self)
        lv_label_set_text_fmt(node_section_hints[NODE_MORE], "%s | Ch %u | %u %s", n->via_mqtt ? "MQTT" : "Mesh", n->channel, n->hops_away, n->hops_away == 1 ? "hop" : "hops");
    else lv_label_set_text_fmt(node_section_hints[NODE_MORE], "%s | Channel %u", n->id == state.self ? "This device" : n->via_mqtt ? "MQTT" : "Mesh", n->channel);
    lv_label_set_text(node_section_hints[NODE_POSITION], n->position ? "Position received" : "No position received");
    node_battery_text(n, text, sizeof(text)); lv_label_set_text(node_values[NODE_BATTERY], text);
    if(isfinite(n->voltage) && n->voltage > 0) lv_label_set_text_fmt(node_values[NODE_VOLTAGE], "%.2f V", (double)n->voltage);
    else lv_label_set_text(node_values[NODE_VOLTAGE], "--");
    if(n->position) {
        lv_label_set_text_fmt(node_values[NODE_LAT], "%.6f", n->latitude / 10000000.0);
        lv_label_set_text_fmt(node_values[NODE_LON], "%.6f", n->longitude / 10000000.0);
    } else {
        lv_label_set_text(node_values[NODE_LAT], "--"); lv_label_set_text(node_values[NODE_LON], "--");
    }
}
static void show_node_section(int index) {
    for(unsigned i = 0; i < NODE_SECTIONS; ++i) {
        bool open = (int)i == index;
        lv_obj_set_hidden(node_section_bodies[i], !open);
        lv_label_set_text(node_section_arrows[i], open ? LV_SYMBOL_UP : LV_SYMBOL_DOWN);
    }
}
static void node_section_clicked(lv_event_t * e) {
    unsigned index = (unsigned)(uintptr_t)lv_event_get_user_data(e);
    if(index >= NODE_SECTIONS) return;
    show_node_section(lv_obj_is_hidden(node_section_bodies[index]) ? (int)index : -1);
}
static void node_detail_clicked(lv_event_t * e) {
    uint32_t id = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    if(!id || id == MESH_BROADCAST_NODE || !find_node(id)) return;
    hide_keyboard(); selected_node = id;
    show_node_section(-1);
    lv_obj_set_hidden(node_list_page, true); lv_obj_set_hidden(node_detail_page, false);
    render_node_detail(); lv_obj_scroll_to_y(node_detail_body, 0, LV_ANIM_OFF);
}
static void nodes_back(lv_event_t * e) {
    LV_UNUSED(e); hide_keyboard(); selected_node = 0;
    lv_obj_set_hidden(node_detail_page, true); lv_obj_set_hidden(node_list_page, false);
    if(node_list_dirty) render_nodes();
}
static void node_message_clicked(lv_event_t * e) {
    LV_UNUSED(e);
    if(selected_node && selected_node != state.self && find_node(selected_node))
        open_chat(ensure_chat(selected_node, 0));
}
static void node_detail_field(lv_obj_t * parent, unsigned index, const char * name) {
    lv_obj_t * line = row(parent);
    lv_obj_set_style_pad_ver(line, 6, 0); lv_obj_set_style_border_width(line, 1, 0);
    lv_obj_set_style_border_color(line, lv_color_hex(LINE), 0); lv_obj_set_style_border_side(line, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_t * caption = label(line, name, MUTED); lv_obj_set_width(caption, lv_pct(38));
    node_values[index] = label(line, "--", INK);
    lv_obj_set_width(node_values[index], 0); lv_obj_set_flex_grow(node_values[index], 1);
    lv_obj_set_style_text_align(node_values[index], LV_TEXT_ALIGN_RIGHT, 0);
}
static lv_obj_t * node_detail_section(unsigned index, const char * title) {
    lv_obj_t * section = panel(node_detail_body);
    lv_obj_set_size(section, lv_pct(100), LV_SIZE_CONTENT); lv_obj_set_scrollable(section, false);
    lv_obj_set_style_pad_all(section, 10, 0); lv_obj_set_style_pad_row(section, 0, 0);
    lv_obj_t * toggle = button(section, "", node_section_clicked, (void *)(uintptr_t)index);
    node_section_buttons[index] = toggle; lv_obj_clean(toggle); plain(toggle);
    lv_obj_set_size(toggle, lv_pct(100), LV_SIZE_CONTENT); lv_obj_set_style_min_height(toggle, 40, 0);
    lv_obj_set_flex_grow(toggle, 0); lv_obj_set_flex_flow(toggle, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(toggle, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(toggle, 8, 0);
    lv_obj_t * heading = form_column(toggle); label(heading, title, INK);
    node_section_hints[index] = label(heading, "", MUTED);
    node_section_arrows[index] = label(toggle, LV_SYMBOL_DOWN, GREEN);
    lv_obj_set_width(node_section_arrows[index], 16); bubble_clicks(toggle);
    lv_obj_t * content = lv_obj_create(section); plain(content);
    lv_obj_set_size(content, lv_pct(100), LV_SIZE_CONTENT); lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(content, 8, 0); lv_obj_set_hidden(content, true);
    node_section_bodies[index] = content;
    return content;
}
static void node_detail_metric(lv_obj_t * parent, unsigned index, const char * caption) {
    lv_obj_t * card = panel(parent); lv_obj_set_scrollable(card, false);
    lv_obj_set_size(card, 0, 76); lv_obj_set_flex_grow(card, 1);
    lv_obj_set_style_pad_all(card, 10, 0); lv_obj_set_style_pad_row(card, 5, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(SOFT), 0); lv_obj_set_style_border_width(card, 0, 0);
    label(card, caption, MUTED); node_values[index] = label(card, "--", INK);
}
static void render_nodes(void) {
    if(selected_node) { if(node_detail_dirty) render_node_detail(); return; }
    if(defer_content_rebuild(node_list)) { node_list_dirty = true; return; }
    node_list_dirty = false;
    int32_t y = lv_obj_get_scroll_y(node_list); lv_obj_clean(node_list);
    char count[32]; snprintf(count, sizeof(count), "Nodes (%u)", (unsigned)state.node_count); lv_label_set_text(node_title, count);
    const char * query = node_search ? lv_textarea_get_text(node_search) : "";
    size_t visible = 0;
    for(size_t i = 0; i < state.node_count; ++i) {
        const mesh_node_t * n = &state.nodes[i]; char id[16]; snprintf(id, sizeof(id), "%08lx", (unsigned long)n->id);
        if(!text_contains(n->name, query) && !text_contains(n->short_name, query) && !text_contains(id, query)) continue;
        ++visible;
        lv_obj_t * card = lv_obj_create(node_list); plain(card); lv_obj_set_width(card, lv_pct(100)); lv_obj_set_height(card, LV_SIZE_CONTENT); lv_obj_set_style_min_height(card, 140, 0); lv_obj_set_style_bg_color(card, lv_color_hex(PAPER), 0); lv_obj_set_style_border_color(card, lv_color_hex(LINE), 0); lv_obj_set_style_border_width(card, 1, 0); lv_obj_set_style_border_side(card, LV_BORDER_SIDE_BOTTOM, 0); lv_obj_set_style_pad_ver(card, 12, 0); lv_obj_set_style_pad_column(card, 10, 0); lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW); lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t * badge = form_column(card); lv_obj_set_width(badge, 80); lv_obj_set_flex_grow(badge, 0);
        lv_obj_set_flex_align(badge, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t * avatar = lv_obj_create(badge); plain(avatar); lv_obj_set_size(avatar, 72, 72); lv_obj_set_style_radius(avatar, LV_RADIUS_CIRCLE, 0); lv_obj_set_style_bg_color(avatar, lv_color_hex(node_color(n->id)), 0); lv_obj_set_style_bg_opa(avatar, LV_OPA_COVER, 0); lv_obj_set_flex_grow(avatar, 0);
        lv_obj_t * avatar_text = label(avatar, n->short_name[0] ? n->short_name : id + 4, INK); lv_obj_set_style_text_align(avatar_text, LV_TEXT_ALIGN_CENTER, 0); lv_obj_center(avatar_text);
        lv_obj_t * info = lv_obj_create(card); plain(info); lv_obj_set_width(info, 0); lv_obj_set_flex_grow(info, 1); lv_obj_set_height(info, LV_SIZE_CONTENT); lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(info, 3, 0);
        lv_obj_t * name = label(info, n->name[0] ? n->name : "Unknown node", INK); lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
        bool is_self = n->id == state.self;
        char text[160];
        if(is_self) {
            snprintf(text, sizeof(text), "This device  |  %s", node_role_text(n->role));
        } else {
            char heard[32]; node_heard_text(n, heard, sizeof(heard));
            snprintf(text, sizeof(text), "Last heard %s", heard);
        }
        label(info, text, is_self ? GREEN : MUTED);
        if(!is_self) label(info, node_role_text(n->role), MUTED);
        snprintf(text, sizeof(text), "!%08lx%s", (unsigned long)n->id, n->via_mqtt ? " | MQTT" : ""); label(info, text, MUTED);
        node_battery_text(n, text, sizeof(text));
        if(n->battery == 101) snprintf(text, sizeof(text), LV_SYMBOL_CHARGE " Power");
        lv_obj_t * battery = label(badge, text, n->battery >= 0 && n->battery < 20 ? RED : MUTED);
        lv_obj_set_style_text_align(battery, LV_TEXT_ALIGN_CENTER, 0);
        if(!is_self) {
            node_signal_text(n, text, sizeof(text));
            label(info, text, MUTED);
        }
        if(!is_self && n->has_rssi) { lv_obj_t * signal = lv_bar_create(info); lv_obj_set_width(signal, lv_pct(100)); lv_obj_set_height(signal, 7); lv_bar_set_range(signal, -120, -30); int value = (int)n->rssi; if(value < -120) value = -120; if(value > -30) value = -30; lv_bar_set_value(signal, value, LV_ANIM_OFF); lv_obj_set_style_bg_color(signal, lv_color_hex(LINE), LV_PART_MAIN); lv_obj_set_style_bg_color(signal, lv_color_hex(GREEN), LV_PART_INDICATOR); }
        lv_obj_t * tail = label(card, LV_SYMBOL_RIGHT, GREEN); lv_obj_set_width(tail, 12);
        lv_obj_set_clickable(card, true);
        lv_obj_add_event_cb(card, node_detail_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)n->id);
        bubble_clicks(card);
    }
    if(!visible) label(node_list, query[0] ? "No matching nodes." : "No nodes received from meshtasticd yet.", MUTED);
    lv_obj_update_layout(node_list); lv_obj_scroll_to_y(node_list, y, LV_ANIM_OFF);
}
static double map_clamp_lat(double latitude) {
    if(latitude < -85.05112878) return -85.05112878;
    if(latitude > 85.05112878) return 85.05112878;
    return latitude;
}
static double map_world_x(double longitude, unsigned zoom) {
    double world = (double)(1u << zoom);
    return (longitude + 180.0) / 360.0 * world;
}
static double map_world_y(double latitude, unsigned zoom) {
    double world = (double)(1u << zoom);
    double radians = map_clamp_lat(latitude) * MAP_PI / 180.0;
    return (1.0 - log(tan(radians) + 1.0 / cos(radians)) / MAP_PI) * 0.5 * world;
}
static bool map_file_exists(const char * path) {
    FILE * file = fopen(path, "rb");
    if(!file) return false;
    fclose(file);
    return true;
}
static void map_save_view(void) {
    if(!map_center_valid || !map_download_root[0]) return;
    mesh_map_view_t view = {map_center_lat, map_center_lon, map_zoom,
                           map_download_scope ? lv_dropdown_get_selected(map_download_scope) : 0};
    map_view_error = !mesh_map_view_save(map_download_root, &view);
}
static bool map_resolve_tile(unsigned zoom, int x, int y, char * path, size_t capacity) {
    const char * roots[] = {map_root, map_download_root, map_source_root, map_builtin_root};
    for(unsigned i = 0; i < sizeof(roots) / sizeof(roots[0]); ++i) {
        if(!roots[i][0]) continue;
        int length = snprintf(path, capacity, "%s/%u/%d/%d.png", roots[i], zoom, x, y);
        if(length > 0 && (size_t)length < capacity && map_file_exists(path)) return true;
    }
    return false;
}
/* Use the closest cached parent if this exact level has not been downloaded. */
static unsigned map_resolve_parent(unsigned zoom, int x, int y, char * path, size_t capacity) {
    for(unsigned level = zoom; level >= 2; --level) {
        unsigned shift = zoom - level;
        if(map_resolve_tile(level, x >> shift, y >> shift, path, capacity)) return level;
    }
    return 0;
}
static void map_free_tile(lv_event_t * e) {
    lv_draw_buf_t * buffer = lv_event_get_user_data(e);
    lv_image_cache_drop(buffer);
    lv_draw_buf_destroy(buffer);
}
/* Sample only the requested part of a parent. The result stays 256x256 even
 * at Z18, so a coarse world tile never becomes a giant transformed image. */
static lv_draw_buf_t * map_enlarge_tile(const char * path, int x, int y, unsigned depth) {
    lv_image_decoder_dsc_t decoder;
    if(lv_image_decoder_open(&decoder, path, NULL) != LV_RESULT_OK) return NULL;
    const lv_draw_buf_t * source = decoder.decoded;
    lv_draw_buf_t * result = NULL;
    if(source && source->header.cf == LV_COLOR_FORMAT_ARGB8888 &&
       source->header.w == MAP_TILE_SIZE && source->header.h == MAP_TILE_SIZE) {
        result = lv_draw_buf_create(MAP_TILE_SIZE, MAP_TILE_SIZE, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
        if(result) {
            unsigned factor = 1u << depth;
            unsigned start_x = ((unsigned)x % factor) * MAP_TILE_SIZE;
            unsigned start_y = ((unsigned)y % factor) * MAP_TILE_SIZE;
            for(unsigned py = 0; py < MAP_TILE_SIZE; ++py) {
                const uint32_t * from = lv_draw_buf_goto_xy(source, 0, (start_y + py) / factor);
                uint32_t * to = lv_draw_buf_goto_xy(result, 0, py);
                for(unsigned px = 0; px < MAP_TILE_SIZE; ++px) to[px] = from[(start_x + px) / factor];
            }
        }
    }
    lv_image_decoder_close(&decoder);
    return result;
}
static void map_prepare_root(void) {
    const char * configured = getenv("MESHTASTIC_MAP_DIR");
    const char * downloaded = getenv("MESHTASTIC_MAP_DOWNLOAD_DIR");
    if(downloaded && *downloaded) snprintf(map_download_root, sizeof(map_download_root), "%s", downloaded);
    else if(getenv("HOME") && *getenv("HOME")) snprintf(map_download_root, sizeof(map_download_root), "%s/.local/share/meshtastic/maps", getenv("HOME"));
    else snprintf(map_download_root, sizeof(map_download_root), "%s", "/var/lib/meshtastic/maps");
    snprintf(map_source_root, sizeof(map_source_root), "%s", configured && *configured ? configured : "/usr/share/meshtastic/maps");
    if(configured && *configured) snprintf(map_root, sizeof(map_root), "%s", configured);
    else if(access(map_download_root, F_OK) == 0) snprintf(map_root, sizeof(map_root), "%s", map_download_root);
    else snprintf(map_root, sizeof(map_root), "%s", "/usr/share/meshtastic/maps");
    while(strlen(map_root) > 1 && map_root[strlen(map_root) - 1] == '/') map_root[strlen(map_root) - 1] = 0;
    const char * server = getenv("MESHTASTIC_TILE_SERVER");
    snprintf(map_tile_server, sizeof(map_tile_server), "%s", server && *server ? server : "https://tile.openstreetmap.de");
    mesh_map_view_t view;
    bool restored = mesh_map_view_load(map_download_root, &view);
    if(!restored) restored = mesh_map_view_load(map_source_root, &view);
    if(!restored) restored = mesh_map_view_discover(map_download_root, &view);
    if(!restored) restored = mesh_map_view_discover(map_source_root, &view);
    if(restored) {
        map_center_lat = view.latitude; map_center_lon = view.longitude; map_zoom = view.zoom;
        map_center_valid = true; map_recenter_requested = true;
        if(map_download_scope) lv_dropdown_set_selected(map_download_scope, view.scope);
    }
}
static int map_wrap_tile(int tile, int world) {
    int wrapped = tile % world;
    return wrapped < 0 ? wrapped + world : wrapped;
}
static int map_display_tile_size(unsigned zoom) {
    int width = lv_obj_get_content_width(map_surface), height = lv_obj_get_content_height(map_surface);
    int world = 1 << zoom;
    /* A tall viewport can exceed the entire Z2 world. Enlarge the same tiles
     * uniformly instead of exposing nonexistent rows beyond the poles. */
    int pitch = (height + world - 1) / world;
    int longest = width > height ? width : height;
    int cache_pitch = (longest + MAP_GRID_MAX - 3) / (MAP_GRID_MAX - 2);
    if(pitch < cache_pitch) pitch = cache_pitch;
    return pitch < MAP_TILE_SIZE ? MAP_TILE_SIZE : pitch;
}
static double map_bound_center_y(double y, unsigned zoom, int pitch) {
    double world = (double)(1u << zoom);
    double half_height = fmax(1, lv_obj_get_content_height(map_surface)) / (2.0 * pitch);
    if(half_height >= world * 0.5) return world * 0.5;
    return fmax(half_height, fmin(world - half_height, y));
}
/* Keep the geographic point under the viewport center when dragging/zooming. */
static void map_capture_center(void) {
    if(!map_surface || !lv_obj_get_child_count(map_surface) || map_loaded_zoom != map_zoom) return;
    double world = (double)(1u << map_zoom);
    double x = map_base_x + (lv_obj_get_scroll_x(map_surface) + lv_obj_get_content_width(map_surface) * 0.5) / map_tile_pitch;
    double y = map_base_y + (lv_obj_get_scroll_y(map_surface) + lv_obj_get_content_height(map_surface) * 0.5) / map_tile_pitch;
    x -= floor(x / world) * world;
    y = map_bound_center_y(y, map_zoom, map_tile_pitch);
    map_center_lon = x / world * 360.0 - 180.0;
    map_center_lat = atan(sinh(MAP_PI * (1.0 - 2.0 * y / world))) * 180.0 / MAP_PI;
    map_center_valid = true;
}
static bool map_level_available(unsigned zoom) {
    int world = 1 << zoom;
    double x = map_world_x(map_center_lon, zoom), y = map_world_y(map_center_lat, zoom);
    int pitch = map_display_tile_size(zoom);
    y = map_bound_center_y(y, zoom, pitch);
    double half_w = fmax(1, lv_obj_get_content_width(map_surface)) / (2.0 * pitch);
    double half_h = fmax(1, lv_obj_get_content_height(map_surface)) / (2.0 * pitch);
    char path[384];
    for(int ty = (int)floor(y - half_h); ty <= (int)floor(y + half_h); ++ty) {
        if(ty < 0 || ty >= world) continue;
        for(int tx = (int)floor(x - half_w); tx <= (int)floor(x + half_w); ++tx)
            if(map_resolve_parent(zoom, map_wrap_tile(tx, world), ty, path, sizeof(path))) return true;
    }
    return false;
}
static uint64_t map_cached_mask(void) {
    if(!map_loaded_zoom) return 0;
    int world = 1 << map_loaded_zoom;
    uint64_t mask = 0; char path[384];
    for(int y = 0; y < map_rows; ++y) {
        int source_y = map_base_y + y;
        if(source_y < 0 || source_y >= world) continue;
        for(int x = 0; x < map_columns; ++x) {
            unsigned level = map_resolve_parent(map_loaded_zoom, map_wrap_tile(map_base_x + x, world), source_y, path, sizeof(path));
            /* A new intermediate parent also improves the visible picture. */
            if(level != map_tile_levels[y * map_columns + x]) return ~map_tiles_mask;
            if(level)
                mask |= UINT64_C(1) << (y * map_columns + x);
        }
    }
    return mask;
}
static void map_bound_scroll(lv_event_t * e) {
    LV_UNUSED(e);
    if(map_rendering || map_bounding_scroll || !map_loaded_zoom) return;
    int max_x = map_columns * map_tile_pitch - lv_obj_get_content_width(map_surface);
    int max_y = map_rows * map_tile_pitch - lv_obj_get_content_height(map_surface);
    if(max_x < 0) max_x = 0;
    if(max_y < 0) max_y = 0;
    int x = lv_obj_get_scroll_x(map_surface), y = lv_obj_get_scroll_y(map_surface);
    int bounded_x = x < 0 ? 0 : x > max_x ? max_x : x;
    int bounded_y = y < 0 ? 0 : y > max_y ? max_y : y;
    /* Also clamp during a fling/fast drag, before a blank edge can be drawn. */
    map_bounding_scroll = true;
    if(x != bounded_x) lv_obj_scroll_to_x(map_surface, bounded_x, LV_ANIM_OFF);
    if(y != bounded_y) lv_obj_scroll_to_y(map_surface, bounded_y, LV_ANIM_OFF);
    map_bounding_scroll = false;
}
static void map_scrolled(lv_event_t * e) {
    LV_UNUSED(e);
    /* Rebuild on the next UI tick, after the scrolling callback has returned. */
    if(!map_rendering && !map_bounding_scroll && !map_pinching && !map_recenter_requested) map_pan_pending = true;
}
static void map_resized(lv_event_t * e) {
    app_ui_map_pinch_end(false);
    LV_UNUSED(e);
    if(map_download_panel) {
        int width = lv_obj_get_content_width(map_surface), height = lv_obj_get_content_height(map_surface);
        lv_obj_set_width(map_download_panel, width < 380 ? (width > 16 ? width - 16 : 1) : 360);
        lv_obj_set_style_max_height(map_download_panel, height > 16 ? height - 16 : 1, 0);
    }
    if(!map_rendering) { map_pan_pending = false; map_dirty = true; map_recenter_requested = true; }
}
static void update_map_selection(void) {
    const mesh_node_t * node = find_node(map_selected_node);
    if(!node || !node->position || !map_status) return;
    const char * name = node->name[0] ? node->name : node->short_name[0] ? node->short_name : "Unknown node";
    char signal[64];
    node_signal_text(node, signal, sizeof(signal));
    lv_label_set_text_fmt(map_status, "%s  !%08lx  %.5f, %.5f  %s",
                          name, (unsigned long)node->id, node->latitude / 10000000.0,
                          node->longitude / 10000000.0, signal);
}
static void map_marker_clicked(lv_event_t * e) {
    if(map_pinching) return;
    map_selected_node = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    update_map_selection();
}
static void map_set_zoom(unsigned zoom) {
    map_zoom = zoom;
    map_pan_pending = false;
    map_recenter_requested = true;
    render_map();
    map_save_view();
}
static void map_zoom_clicked(lv_event_t * e) {
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    if(delta != -1 && delta != 1) return;
    map_capture_center(); map_pan_pending = false;
    int next = (int)map_zoom + delta;
    if(next < 2 || next > 18) {
        lv_label_set_text(map_status, delta < 0 ? "Already at the widest view (Z2)." : "Already at the closest view (Z18).");
        return;
    }
    while(next >= 2 && next <= 18 && !map_level_available((unsigned)next)) next += delta;
    if(next < 2 || next > 18) {
        lv_label_set_text(map_status, delta < 0 ?
            "No lower zoom downloaded here. Choose World overview to add a wider map." :
            "No higher zoom downloaded here. Download this area for more detail.");
        return;
    }
    map_set_zoom((unsigned)next);
}
static void map_finish_pinch(void * unused) {
    LV_UNUSED(unused);
    if(!map_surface || !map_pinching) return;
    if(!app_ui_map_pinch_active()) { app_ui_map_pinch_end(false); return; }
    map_pinching = false;
    lv_obj_set_scroll_dir(map_surface, LV_DIR_ALL);
    map_set_zoom(map_pinch_zoom);
}
static bool map_point_inside(lv_obj_t * obj, int x, int y) {
    if(!obj || lv_obj_is_hidden(obj)) return false;
    lv_area_t a; lv_obj_get_coords(obj, &a);
    return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
}
bool app_ui_map_touch_allowed(int x, int y) {
    if(!map_surface || !tabview || lv_tabview_get_tab_active(tabview) != 2) return false;
    if((keyboard && !lv_obj_is_hidden(keyboard)) ||
       (activity_popup && !lv_obj_is_hidden(activity_popup)) ||
       (map_download_panel && !lv_obj_is_hidden(map_download_panel))) return false;
    return map_point_inside(map_surface, x, y) &&
           !map_point_inside(map_zoom_controls, x, y) &&
           !map_point_inside(map_fit, x, y) &&
           !map_point_inside(map_download_toggle, x, y);
}
bool app_ui_map_pinch_begin(void) {
    if(!map_surface || lv_tabview_get_tab_active(tabview) != 2 || map_pinching) return false;
    lv_obj_stop_scroll_anim(map_surface);
    map_capture_center(); map_pan_pending = false;
    map_pinching = true; map_pinch_start_zoom = map_pinch_zoom = map_zoom;
    lv_obj_set_scroll_dir(map_surface, LV_DIR_NONE);
    return true;
}
bool app_ui_map_pinch_active(void) {
    return map_pinching && tabview && lv_tabview_get_tab_active(tabview) == 2 &&
           (!map_download_panel || lv_obj_is_hidden(map_download_panel)) &&
           (!activity_popup || lv_obj_is_hidden(activity_popup)) &&
           (!keyboard || lv_obj_is_hidden(keyboard));
}
void app_ui_map_pinch_update(double scale) {
    if(!app_ui_map_pinch_active() || !isfinite(scale) || scale <= 0) return;
    /* Bound before converting to int, even for malformed input. */
    double next = (double)map_pinch_start_zoom + round(log2(scale));
    if(next < 2) next = 2;
    if(next > 18) next = 18;
    if((unsigned)next != map_pinch_zoom && map_level_available((unsigned)next)) map_pinch_zoom = (unsigned)next;
    lv_label_set_text_fmt(map_zoom_label, "Z%u", map_pinch_zoom);
}
void app_ui_map_pinch_end(bool commit) {
    lv_async_call_cancel(map_finish_pinch, NULL);
    if(!map_pinching) return;
    if(commit && app_ui_map_pinch_active()) {
        /* Defer tile deletion until after Wayland/input dispatch. */
        lv_async_call(map_finish_pinch, NULL);
    } else {
        map_pinching = false;
        lv_obj_set_scroll_dir(map_surface, LV_DIR_ALL);
        lv_label_set_text_fmt(map_zoom_label, "Z%u", map_zoom);
    }
}
static void map_fit_clicked(lv_event_t * e) {
    LV_UNUSED(e);
    double xs[MESH_NODES_MAX], min_y = 1.0, max_y = 0.0;
    unsigned count = 0;
    for(size_t i = 0; i < state.node_count && count < MESH_NODES_MAX; ++i) {
        const mesh_node_t * node = &state.nodes[i];
        double lat = node->latitude / 10000000.0, lon = node->longitude / 10000000.0;
        if(!node->position || lat < -90 || lat > 90 || lon < -180 || lon > 180) continue;
        double x = map_world_x(lon, 0), y = map_world_y(lat, 0);
        if(x >= 1.0) x -= 1.0;
        unsigned j = count++;
        while(j && xs[j - 1] > x) { xs[j] = xs[j - 1]; --j; }
        xs[j] = x;
        min_y = fmin(min_y, y); max_y = fmax(max_y, y);
    }
    if(!count) {
        lv_label_set_text(map_status, "No nodes with a position. Keeping the current map.");
        return;
    }
    /* Use the complement of the largest longitude gap, so nearby nodes on
     * opposite sides of the date line do not zoom out to the whole world. */
    double gap = -1.0, left = xs[0];
    for(unsigned i = 0; i < count; ++i) {
        double next = i + 1 < count ? xs[i + 1] : xs[0] + 1.0;
        if(next - xs[i] > gap) { gap = next - xs[i]; left = i + 1 < count ? xs[i + 1] : xs[0]; }
    }
    double span_x = fmax(0.0, 1.0 - gap), span_y = max_y - min_y;
    double center_x = left + span_x * 0.5;
    center_x -= floor(center_x);
    map_center_lon = center_x * 360.0 - 180.0;
    map_center_lat = atan(sinh(MAP_PI * (1.0 - min_y - max_y))) * 180.0 / MAP_PI;
    double available_w = fmax(32, lv_obj_get_content_width(map_surface) - 96);
    double available_h = fmax(32, lv_obj_get_content_height(map_surface) - 96);
    unsigned zoom = map_zoom;
    if(span_x > 1e-9 || span_y > 1e-9) {
        zoom = 18;
        while(zoom > 2 && (span_x * map_display_tile_size(zoom) * (1u << zoom) > available_w ||
                          span_y * map_display_tile_size(zoom) * (1u << zoom) > available_h)) --zoom;
    }
    map_zoom = zoom; map_center_valid = true; map_pan_pending = false;
    map_recenter_requested = true;
    render_map(); map_save_view();
    if(span_x * map_display_tile_size(zoom) * (1u << zoom) > available_w || span_y * map_display_tile_size(zoom) * (1u << zoom) > available_h)
        lv_label_set_text(map_status, "Nodes are too far apart to fit at Z2. Drag to see the others.");
}
static void map_download_bounds(double * west, double * south, double * east, double * north) {
    bool found = false;
    double min_lon = 180.0, min_lat = 90.0, max_lon = -180.0, max_lat = -90.0;
    double first_lat = 0.0, first_lon = 0.0;
    for(size_t i = 0; i < state.node_count; ++i) {
        const mesh_node_t * node = &state.nodes[i];
        if(!node->position) continue;
        double latitude = node->latitude / 10000000.0;
        double longitude = node->longitude / 10000000.0;
        if(latitude < -85.0 || latitude > 85.0 || longitude < -180.0 || longitude > 180.0) continue;
        if(latitude < min_lat) min_lat = latitude;
        if(latitude > max_lat) max_lat = latitude;
        if(longitude < min_lon) min_lon = longitude;
        if(longitude > max_lon) max_lon = longitude;
        if(!found) { first_lat = latitude; first_lon = longitude; }
        found = true;
    }
    if(!found) {
        /* Shenzhen is the bundled map example and a useful first download for
         * a board without GPS data yet. */
        *west = 113.70; *south = 22.38; *east = 114.65; *north = 22.92;
        return;
    }
    double lon_span = max_lon - min_lon;
    double lat_span = max_lat - min_lat;
    if(lon_span > 2.0 || lat_span > 2.0) {
        double center_lat = first_lat;
        double center_lon = first_lon;
        *west = center_lon - 0.25; *east = center_lon + 0.25;
        *south = center_lat - 0.25; *north = center_lat + 0.25;
        return;
    }
    double lon_margin = fmax(0.05, lon_span * 0.20);
    double lat_margin = fmax(0.05, lat_span * 0.20);
    *west = fmax(-180.0, min_lon - lon_margin);
    *east = fmin(180.0, max_lon + lon_margin);
    *south = fmax(-85.0, min_lat - lat_margin);
    *north = fmin(85.0, max_lat + lat_margin);
}
static void map_download_refresh(void) {
    if(!map_downloader || !map_download_status) return;
    mesh_map_download_snapshot_t snapshot;
    mesh_map_downloader_snapshot(map_downloader, &snapshot);
    unsigned ready = snapshot.downloaded + snapshot.cached;
    unsigned percent = snapshot.total ? (unsigned)fmin(100.0, ready * 100.0 / snapshot.total) : 0;
    if(map_download_toggle) {
        lv_obj_t * caption = lv_obj_get_child(map_download_toggle, 0);
        if(snapshot.active) lv_label_set_text_fmt(caption, LV_SYMBOL_DOWNLOAD " %s %u%%", snapshot.cancelling ? "Stopping" : "Maps", percent);
        else lv_label_set_text(caption, snapshot.error || snapshot.failed ? LV_SYMBOL_WARNING " Maps" : LV_SYMBOL_DOWNLOAD " Offline maps");
    }
    if(map_download_progress) {
        lv_bar_set_value(map_download_progress, (int32_t)percent, LV_ANIM_OFF);
        lv_obj_set_hidden(map_download_progress, !snapshot.active && !snapshot.total);
    }
    if(snapshot.active) {
        char eta[48] = "";
        if(snapshot.remaining_seconds) snprintf(eta, sizeof(eta), " | ~%u min left", (snapshot.remaining_seconds + 59) / 60);
        lv_label_set_text_fmt(map_download_status, "%s %u/%u ready | %.1f MB | %.1f KB/s%s | %u failed",
            snapshot.cancelling ? "Stopping..." : "Downloading:", snapshot.downloaded + snapshot.cached, snapshot.total,
            snapshot.bytes / (1024.0 * 1024.0), snapshot.bytes_per_second / 1024.0, eta, snapshot.failed);
        if(map_download) {
            lv_obj_t * caption = lv_obj_get_child(map_download, 0);
            if(caption) lv_label_set_text(caption, snapshot.cancelling ? "Stopping..." : "Stop download");
        }
    } else {
        lv_label_set_text(map_download_status, snapshot.message[0] ? snapshot.message : "Ready to download over Wi-Fi. Saved maps work offline.");
        if(map_download) {
            lv_obj_t * caption = lv_obj_get_child(map_download, 0);
            if(caption) lv_label_set_text(caption, "Download area");
        }
    }
    lv_obj_set_style_text_color(map_download_status, lv_color_hex(snapshot.error || snapshot.failed ? RED : MUTED), 0);
    enabled(map_download, !snapshot.cancelling);
    if(map_download_scope) enabled(map_download_scope, !snapshot.active);
    bool finished = !snapshot.active && map_download_was_active;
    bool updated = snapshot.active && ready != map_displayed_tiles && lv_tick_elaps(map_last_refresh) >= 2000;
    if(finished || (updated && lv_tabview_get_tab_active(tabview) == 2)) {
        snprintf(map_root, sizeof(map_root), "%s", map_download_root);
        map_displayed_tiles = ready; map_last_refresh = lv_tick_get();
        /* Downloads for other levels/continents do not change this picture. */
        if(map_cached_mask() != map_tiles_mask) map_dirty = true;
    }
    map_download_was_active = snapshot.active;
}
static void map_download_panel_clicked(lv_event_t * e) {
    LV_UNUSED(e);
    bool opening = lv_obj_is_hidden(map_download_panel);
    close_activity();
    if(opening) {
        map_download_refresh(); lv_obj_set_hidden(map_download_panel, false);
        lv_obj_scroll_to_y(map_download_panel, 0, LV_ANIM_OFF); lv_obj_move_foreground(map_download_panel);
    } else close_map_download();
}
static void map_download_close_clicked(lv_event_t * e) { LV_UNUSED(e); close_map_download(); }
static void map_download_clicked(lv_event_t * e) {
    LV_UNUSED(e);
    if(!map_downloader) return;
    mesh_map_download_snapshot_t snapshot;
    mesh_map_downloader_snapshot(map_downloader, &snapshot);
    if(snapshot.active) {
        mesh_map_downloader_cancel(map_downloader);
        map_download_refresh();
        return;
    }
    double west, south, east, north;
    map_download_bounds(&west, &south, &east, &north);
    unsigned scope = lv_dropdown_get_selected(map_download_scope);
    bool world_overview = scope == 3;
    unsigned min_zoom = world_overview ? 2 : 10;
    unsigned max_zoom = world_overview ? 5 : scope == 1 ? 13 : 15;
    if(world_overview) { west = -180.0; east = 180.0; south = -85.05112878; north = 85.05112878; }
    if(scope == 0) {
        double latitude = map_center_valid ? map_center_lat : (south + north) * 0.5;
        double longitude = map_center_valid ? map_center_lon : (west + east) * 0.5;
        double lon_radius = 5.0 / (111.32 * fmax(0.087, cos(latitude * MAP_PI / 180.0)));
        west = fmax(-180.0, longitude - lon_radius); east = fmin(180.0, longitude + lon_radius);
        south = fmax(-85.0, latitude - 5.0 / 111.32); north = fmin(85.0, latitude + 5.0 / 111.32);
    }
    if(mesh_map_downloader_start(map_downloader, map_download_root, map_tile_server, min_zoom, max_zoom,
                                 west, south, east, north)) {
        map_zoom = world_overview ? 2 : map_zoom < min_zoom ? min_zoom : map_zoom > max_zoom ? max_zoom : map_zoom;
        map_pan_pending = false; map_displayed_tiles = 0; map_last_refresh = lv_tick_get();
        snprintf(map_root, sizeof(map_root), "%s", map_download_root);
        map_center_lat = (south + north) * 0.5;
        map_center_lon = (west + east) * 0.5;
        map_center_valid = true;
        map_save_view();
        map_download_was_active = true;
        if(world_overview) lv_label_set_text(map_download_status, "Downloading world overview: Z2-5, 1360 tiles. Coarse levels first.");
        else lv_label_set_text_fmt(map_download_status, "Downloading Wi-Fi map for %.2f,%.2f to %.2f,%.2f",
                                  west, south, east, north);
        map_recenter_requested = true;
        render_map();
    } else {
        mesh_map_downloader_snapshot(map_downloader, &snapshot);
        lv_label_set_text(map_download_status, snapshot.error ? snapshot.message : "Map download could not be started");
    }
}
static void render_map(void) {
    if(!map_surface || map_rendering || map_pinching) return;
    if(defer_content_rebuild(map_surface)) { map_dirty = true; return; }
    map_rendering = true;
    lv_obj_update_layout(map_surface);
    bool restore_scroll = lv_obj_get_child_count(map_surface) > 0 && !map_recenter_requested;
    lv_coord_t old_scroll_x = lv_obj_get_scroll_x(map_surface);
    lv_coord_t old_scroll_y = lv_obj_get_scroll_y(map_surface);
    if(!map_root[0]) map_prepare_root();
    if(!map_center_valid) {
        bool found = false;
        for(size_t i = 0; i < state.node_count; ++i) {
            if(state.nodes[i].position && state.nodes[i].id == state.self) {
                map_center_lat = state.nodes[i].latitude / 10000000.0;
                map_center_lon = state.nodes[i].longitude / 10000000.0;
                found = true;
                break;
            }
        }
        if(!found) for(size_t i = 0; i < state.node_count; ++i) {
            if(state.nodes[i].position) {
                map_center_lat = state.nodes[i].latitude / 10000000.0;
                map_center_lon = state.nodes[i].longitude / 10000000.0;
                found = true;
                break;
            }
        }
        if(!found) { map_center_lat = 0.0; map_center_lon = 0.0; map_center_valid = false; }
        else map_center_valid = true;
    }
    /* If no exact or parent tile covers the saved view, try a wider area. */
    if(!map_loaded_zoom && !map_level_available(map_zoom)) {
        unsigned fallback = map_zoom;
        while(fallback > 2 && !map_level_available(fallback)) --fallback;
        if(map_level_available(fallback)) { map_zoom = fallback; map_center_valid = true; }
    }
    int view_width = lv_obj_get_content_width(map_surface);
    int view_height = lv_obj_get_content_height(map_surface);
    int pitch = map_display_tile_size(map_zoom);
    int world = 1 << map_zoom;
    int columns = (view_width + pitch - 1) / pitch + 2;
    int rows = (view_height + pitch - 1) / pitch + 2;
    if(columns < 3) columns = 3;
    if(rows < 3) rows = 3;
    if(rows > world) rows = world;
    if(map_tile_pitch != pitch || map_columns != columns || map_rows != rows) restore_scroll = false;
    map_tile_pitch = pitch; map_columns = columns; map_rows = rows;
    double center_x = map_world_x(map_center_lon, map_zoom);
    double center_y = map_bound_center_y(map_world_y(map_center_lat, map_zoom), map_zoom, pitch);
    map_center_lat = atan(sinh(MAP_PI * (1.0 - 2.0 * center_y / world))) * 180.0 / MAP_PI;
    int base_x = (int)floor(center_x) - columns / 2;
    int base_y = (int)floor(center_y) - rows / 2;
    /* Only actual map rows participate in scrolling. Longitude wraps; latitude
     * stops at the Web Mercator bounds instead of adding blank polar tiles. */
    if(base_y < 0) base_y = 0;
    if(base_y > world - rows) base_y = world - rows;
    map_base_x = base_x; map_base_y = base_y; map_loaded_zoom = map_zoom;
    lv_obj_clean(map_surface);
    map_tile_count = 0;
    lv_obj_t * canvas = lv_obj_create(map_surface);
    plain(canvas);
    lv_obj_set_clickable(canvas, false);
    lv_obj_set_size(canvas, columns * pitch, rows * pitch);
    lv_obj_set_style_bg_color(canvas, lv_color_hex(0xEAF1ED), 0);
    lv_obj_set_style_bg_opa(canvas, LV_OPA_COVER, 0);
    unsigned tiles_found = 0, fallback_level = map_zoom; map_tiles_mask = 0;
    memset(map_tile_levels, 0, sizeof(map_tile_levels));
    for(int tile_y = 0; tile_y < rows; ++tile_y) {
        int source_y = base_y + tile_y;
        for(int tile_x = 0; tile_x < columns; ++tile_x) {
            int source_x = map_wrap_tile(base_x + tile_x, world);
            char real_path[384];
            unsigned level = source_y >= 0 && source_y < world ? map_resolve_parent(map_zoom, source_x, source_y, real_path, sizeof(real_path)) : 0;
            lv_draw_buf_t * enlarged = NULL;
            if(level && level < map_zoom) {
                char decoder_path[388]; snprintf(decoder_path, sizeof(decoder_path), "A:%s", real_path);
                enlarged = map_enlarge_tile(decoder_path, source_x, source_y, map_zoom - level);
                if(!enlarged) level = 0;
            }
            if(level && map_tile_count < sizeof(map_tile_paths) / sizeof(map_tile_paths[0])) {
                snprintf(map_tile_paths[map_tile_count], sizeof(map_tile_paths[0]), "A:%s", real_path);
                lv_obj_t * image = lv_image_create(canvas);
                lv_obj_set_pos(image, tile_x * pitch, tile_y * pitch);
                lv_image_set_src(image, enlarged ? (const void *)enlarged : map_tile_paths[map_tile_count]);
                lv_obj_set_size(image, pitch, pitch);
                lv_image_set_inner_align(image, LV_IMAGE_ALIGN_STRETCH);
                if(enlarged) lv_obj_add_event_cb(image, map_free_tile, LV_EVENT_DELETE, enlarged);
                ++map_tile_count;
                ++tiles_found;
                if(level < fallback_level) fallback_level = level;
                map_tile_levels[tile_y * columns + tile_x] = level;
                map_tiles_mask |= UINT64_C(1) << (tile_y * columns + tile_x);
            } else {
                lv_obj_t * missing = lv_obj_create(canvas);
                plain(missing);
                lv_obj_set_clickable(missing, false);
                lv_obj_set_pos(missing, tile_x * pitch, tile_y * pitch);
                lv_obj_set_size(missing, pitch, pitch);
                lv_obj_set_style_bg_color(missing, lv_color_hex(0xEAF1ED), 0);
                lv_obj_set_style_bg_opa(missing, LV_OPA_COVER, 0);
                lv_obj_set_style_border_color(missing, lv_color_hex(LINE), 0);
                lv_obj_set_style_border_width(missing, 1, 0);
            }
        }
    }
    if(!tiles_found) {
        lv_obj_t * hint = label(map_surface, "No downloaded map here.\nChoose a download range below the zoom controls.", MUTED);
        lv_obj_set_floating(hint, true);
        lv_obj_set_width(hint, lv_pct(90)); lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(hint);
    }
    unsigned positioned = 0;
    bool selected_visible = false;
    for(size_t i = 0; i < state.node_count; ++i) {
        const mesh_node_t * node = &state.nodes[i];
        if(!node->position) continue;
        ++positioned;
        double node_x = map_world_x(node->longitude / 10000000.0, map_zoom);
        double node_y = map_world_y(node->latitude / 10000000.0, map_zoom);
        while(node_x - center_x < -world / 2.0) node_x += world;
        while(node_x - center_x > world / 2.0) node_x -= world;
        double pixel_x = (node_x - base_x) * pitch;
        double pixel_y = (node_y - base_y) * pitch;
        if(pixel_x < -32 || pixel_y < -32 || pixel_x > columns * pitch + 32 || pixel_y > rows * pitch + 32) continue;
        lv_obj_t * marker = lv_button_create(canvas);
        lv_obj_set_size(marker, 32, 32);
        lv_obj_set_pos(marker, (lv_coord_t)pixel_x - 16, (lv_coord_t)pixel_y - 16);
        lv_obj_set_style_bg_color(marker, lv_color_hex(node->id == state.self ? GREEN : TAB_BLUE), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(marker, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(marker, lv_color_hex(PAPER), LV_PART_MAIN);
        lv_obj_set_style_border_width(marker, 2, LV_PART_MAIN);
        lv_obj_set_style_radius(marker, LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_style_shadow_width(marker, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(marker, 0, LV_PART_MAIN);
        lv_obj_add_event_cb(marker, map_marker_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)node->id);
        if(node->id == map_selected_node) selected_visible = true;
        lv_obj_t * marker_text = label(marker, node->id == state.self ? "ME" : "*", PAPER);
        lv_obj_set_width(marker_text, lv_pct(100));
        lv_obj_set_style_text_align(marker_text, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(marker_text);
    }
    if(map_zoom_label) lv_label_set_text_fmt(map_zoom_label, "Z%u", map_zoom);
    if(map_status) {
        if(!tiles_found) lv_label_set_text_fmt(map_status, "Z%u is not downloaded here | %u nodes with position", map_zoom, positioned);
        else if(fallback_level < map_zoom) lv_label_set_text_fmt(map_status, "Z%u | Enlarged Z%u map | %u nodes with position", map_zoom, fallback_level, positioned);
        else lv_label_set_text_fmt(map_status, "Offline Z%u | %u nodes with position", map_zoom, positioned);
    }
    if(selected_visible) update_map_selection();
    else map_selected_node = 0;
    lv_obj_update_layout(map_surface);
    if(restore_scroll) {
        lv_obj_scroll_to_x(map_surface, old_scroll_x, LV_ANIM_OFF);
        lv_obj_scroll_to_y(map_surface, old_scroll_y, LV_ANIM_OFF);
    } else {
        lv_obj_scroll_to_x(map_surface, (lv_coord_t)round((center_x - base_x) * pitch - view_width * 0.5), LV_ANIM_OFF);
        lv_obj_scroll_to_y(map_surface, (lv_coord_t)round((center_y - base_y) * pitch - view_height * 0.5), LV_ANIM_OFF);
    }
    if(map_view_error && map_status) lv_label_set_text(map_status, "Map view could not be saved. Downloaded tiles are kept.");
    map_recenter_requested = false;
    map_dirty = false; map_rendering = false;
}
static bool map_positions_changed(const mesh_snapshot_t * before, const mesh_snapshot_t * after) {
    if(before->node_count != after->node_count) return true;
    for(size_t i = 0; i < after->node_count; ++i) {
        const mesh_node_t * a = &before->nodes[i], * b = &after->nodes[i];
        if(a->id != b->id || a->position != b->position || a->latitude != b->latitude || a->longitude != b->longitude) return true;
    }
    return false;
}
static void layout(void) {
    if(!body || !keyboard) return;
    int width = lv_obj_get_width(screen), height = lv_obj_get_height(screen);
    if(chat_actions_overlay) {
        int dialog_width = width > 444 ? 420 : width - 24;
        lv_obj_set_width(chat_menu, dialog_width); lv_obj_set_width(chat_clear_panel, dialog_width);
        lv_obj_set_style_max_height(chat_menu, height - 24, 0);
        lv_obj_set_style_max_height(chat_clear_panel, height - 24, 0);
    }
    bool wide = width > height;
    bool compact = height < 500 || !lv_obj_is_hidden(keyboard);
    bool small_keyboard = height < 600 && !lv_obj_is_hidden(keyboard);
    lv_obj_set_hidden(app_header, small_keyboard);
    lv_obj_set_hidden(byte_label, small_keyboard);
    lv_obj_set_hidden(node_heading, small_keyboard);
    if(settings_footer) lv_obj_set_hidden(settings_footer, !lv_obj_is_hidden(keyboard));
    if(settings_back) lv_obj_set_height(settings_back, compact ? 32 : 40);
    if(radio_save_status) lv_obj_set_style_max_height(lv_obj_get_parent(radio_save_status), compact ? 48 : 80, 0);
    if(start_button) lv_obj_set_height(start_button, compact ? 32 : 40);
    lv_obj_set_height(notice, compact ? 18 : 32);
    lv_obj_set_hidden(notice, !lv_obj_is_hidden(keyboard) ||
        lv_tabview_get_tab_active(tabview) == 2 ||
        (lv_tabview_get_tab_active(tabview) == 0 && !state.error && !state.history_error && state.active && state.config_ready));
    lv_obj_set_style_pad_all(body, width < 400 || compact ? 8 : 16, 0);
    lv_obj_set_style_pad_column(body, 12, 0); lv_obj_set_style_pad_row(body, 12, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(app_header, width < 400 ? 8 : 16, 0);
    lv_obj_set_style_text_font(header_title, width < 400 ? LV_FONT_DEFAULT : &lv_font_montserrat_20, 0);
    if(activity_popup) {
        lv_obj_set_width(activity_popup, width < 344 ? width - 24 : 320);
        lv_obj_set_style_max_height(activity_popup, height - 72, 0);
        lv_obj_align(activity_popup, LV_ALIGN_TOP_RIGHT, -12, 60);
    }
    lv_obj_set_width(workspace, lv_pct(100)); lv_obj_set_height(workspace, 0);
    lv_obj_set_flex_grow(workspace, 1);
    lv_obj_set_style_pad_all(workspace, width < 400 || compact ? 8 : 14, 0);
    lv_obj_set_flex_flow(workspace, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(workspace_content, lv_pct(100)); lv_obj_set_height(workspace_content, 0); lv_obj_set_flex_grow(workspace_content, 1);
    lv_obj_set_width(tabview, lv_pct(100)); lv_obj_set_height(tabview, 0); lv_obj_set_flex_grow(tabview, 1);
    if(!layout_orientation_valid || layout_wide != wide) {
        lv_tabview_set_tab_bar_position(tabview, wide ? LV_DIR_LEFT : LV_DIR_BOTTOM);
        lv_tabview_set_tab_bar_size(tabview, wide ? 90 : 60);
        layout_wide = wide; layout_orientation_valid = true;
    }
    if(tabbar) lv_obj_set_hidden(tabbar, false);
    lv_obj_set_height(input, height < 600 ? 54 : 72);
    lv_obj_set_height(keyboard, height < 400 ? height / 3 : height < 600 ? height * 2 / 5 : 220);
}
static void resized(lv_event_t * e) {
    LV_UNUSED(e);
    close_chat_actions();
    app_ui_map_pinch_end(false);
    close_activity();
    close_map_download();
    uint32_t active_tab = lv_tabview_get_tab_active(tabview);
    bool was_adjusting = adjusting_tab_layout; adjusting_tab_layout = true;
    layout(); lv_tabview_set_active(tabview, active_tab, LV_ANIM_OFF);
    adjusting_tab_layout = was_adjusting;
}
static bool chat_names_changed(void) {
    if(state.self != previous.self || state.node_count != previous.node_count) return true;
    for(size_t i = 0; i < state.node_count; ++i) {
        const mesh_node_t * a = &state.nodes[i], * b = &previous.nodes[i];
        if(a->id != b->id || strcmp(a->name, b->name) || strcmp(a->short_name, b->short_name)) return true;
    }
    return false;
}
static bool active_messages_changed(void) {
    if(active_chat < 0) return false;
    const mesh_chat_t * chat = &chats[active_chat];
    size_t old = 0;
    for(size_t i = 0; i < state.message_count; ++i) {
        if(!mesh_chat_contains(chat, &state.messages[i])) continue;
        while(old < previous.message_count && !mesh_chat_contains(chat, &previous.messages[old])) ++old;
        if(old == previous.message_count || memcmp(&state.messages[i], &previous.messages[old], sizeof(mesh_message_t))) return true;
        ++old;
    }
    while(old < previous.message_count) if(mesh_chat_contains(chat, &previous.messages[old++])) return true;
    return false;
}
static void refresh_visible_pages(void) {
    if(lv_tabview_get_tab_active(tabview) == 0) {
        if(active_chat >= 0) {
            if(messages_dirty) { update_chat_header(); render_messages(); }
            mark_chat_read();
        } else if(chat_list_dirty) render_conversations();
    } else if(lv_tabview_get_tab_active(tabview) == 1) {
        if(selected_node ? node_detail_dirty : node_list_dirty) render_nodes();
    } else if(lv_tabview_get_tab_active(tabview) == 2 && map_dirty && !lv_obj_is_scrolling(map_surface)) {
        render_map();
    }
}
static void refresh(lv_timer_t * unused) {
    LV_UNUSED(unused); mesh_backend_snapshot(backend, &state); map_download_refresh();
    if(previous.revision && state.history_generation != previous.history_generation) {
        hide_keyboard(); active_chat = -1; chat_count = 0; memset(chats, 0, sizeof(chats));
        memset(chat_list_scroll, 0, sizeof(chat_list_scroll));
        lv_textarea_set_text(input, ""); lv_textarea_set_text(contact_search, "");
        chat_visible_limit = CHAT_PAGE_SIZE; history_prepend_pending = false;
        chat_list_dirty = messages_dirty = true;
        show_chat_section(CHAT_HOME);
    }
    if(map_pan_pending && !map_pinching && !lv_obj_is_scrolling(map_surface)) {
        map_capture_center(); map_pan_pending = false;
        map_recenter_requested = true; map_dirty = true; map_save_view();
    }
    if(auto_connect && !state.active && !state.busy) {
        /* meshtasticd can take a few seconds to finish SPI/radio startup. Keep
         * retrying in the background instead of leaving the user at Connect. */
        if(++reconnect_ticks >= 20) {
            mesh_config_t reconnect_config;
            mesh_backend_config(backend, &reconnect_config);
            mesh_backend_start(backend, &reconnect_config);
            reconnect_ticks = 0;
        }
    } else if(state.active || state.busy) reconnect_ticks = 0;
    if(state.revision != previous.revision || !previous.revision) {
        lv_label_set_text(state_label, state.busy ? "CONNECTING..." : state.active ? (state.config_ready ? "DAEMON ONLINE" : "READING SETTINGS...") : state.error ? "NEEDS ATTENTION" : "DAEMON OFFLINE");
        lv_obj_set_style_text_color(state_label, lv_color_hex(state.error ? RED : GREEN), 0);
        bool online = state.active && state.config_ready && !state.busy;
        uint32_t link_color = online ? GREEN : state.active || state.busy ? MUTED : RED;
        lv_label_set_text(header_status, state.busy ? "Linking" : state.active ? (state.config_ready ? "Online" : "Syncing") : "Offline");
        lv_obj_set_style_text_color(header_status, lv_color_hex(link_color), 0);
        lv_obj_set_style_bg_color(header_link, lv_color_hex(online ? SOFT : state.active || state.busy ? LINE : 0xF8E5E2), 0);
        lv_obj_set_hidden(header_link_symbol, online);
        lv_label_set_text(header_link_symbol, state.active || state.busy ? LV_SYMBOL_REFRESH : LV_SYMBOL_CLOSE);
        lv_obj_set_style_text_color(header_link_symbol, lv_color_hex(link_color), 0);
        for(unsigned i = 0; i < 3; ++i) lv_obj_set_hidden(header_link_lines[i], !online);
        const char * connection = state.connection_detail[0] ? state.connection_detail : state.message;
        lv_label_set_text(notice, state.history_error ? state.history_detail :
            (!state.active || !state.config_ready) && state.config_status == MESH_CONFIG_IDLE ? connection : state.message);
        if(state.last_connection_error[0]) lv_label_set_text_fmt(radio_hint, "%s\nLast connection error: %s", connection, state.last_connection_error);
        else lv_label_set_text(radio_hint, connection);
 lv_obj_set_style_text_color(notice, lv_color_hex(state.error || state.history_error ? RED : MUTED), 0);
        /* Use the last device values, not the uncommitted settings form. */
        mesh_config_t device_config; mesh_backend_config(backend, &device_config);
        const char * device_name = device_config.name[0] ? device_config.name : "Local device";
        lv_label_set_text(device_name_label, device_name);
        if(device_config.short_name[0]) lv_label_set_text(device_avatar, device_config.short_name);
        else if(state.self) lv_label_set_text_fmt(device_avatar, "%04lx", (unsigned long)(state.self & 0xffff));
        else lv_label_set_text(device_avatar, "ME");
        if(state.self) lv_label_set_text_fmt(identity, "!%08lx", (unsigned long)state.self);
        else lv_label_set_text(identity, state.active ? "Reading device identity..." : "Device ID unavailable");
        lv_label_set_text_fmt(connection_identity, "%s\n%s", device_name, lv_label_get_text(identity));
        lv_label_set_text_fmt(metrics, "%u nodes\nMessages this app session: TX %lu / RX %lu\nTX = accepted by daemon", (unsigned)state.node_count, (unsigned long)state.tx, (unsigned long)state.rx);
        lv_label_set_text_fmt(activity_tx, "%lu", (unsigned long)state.tx);
        lv_label_set_text_fmt(activity_rx, "%lu", (unsigned long)state.rx);
        sync_chats();
        bool nodes_changed = state.self != previous.self || state.node_count != previous.node_count || memcmp(state.nodes, previous.nodes, sizeof(state.nodes));
        if(nodes_changed || state.active != previous.active || state.config_ready != previous.config_ready ||
           state.key_exchange_count != previous.key_exchange_count ||
           memcmp(state.key_exchanges, previous.key_exchanges, sizeof(state.key_exchanges))) update_chat_header();
        bool map_changed = map_positions_changed(&previous, &state);
        bool names_changed = chat_names_changed();
        bool channels_changed = state.config_ready != previous.config_ready || memcmp(state.channels, previous.channels, sizeof(state.channels));
        if(active_messages_changed() || names_changed || channels_changed) messages_dirty = true;
        if(state.message_count != previous.message_count || memcmp(state.messages, previous.messages, sizeof(state.messages)) || names_changed || channels_changed) chat_list_dirty = true;
        if(chat_list_dirty) update_chat_categories();
        if(nodes_changed) node_list_dirty = node_detail_dirty = true;
        if(state.active != previous.active) node_detail_dirty = true;
        if(map_changed) map_dirty = true;
    }
    /* Brief activity feedback reflects chat counts; it is not an RF traffic meter. */
    static uint32_t tx_flash, rx_flash;
    if(!previous.revision) tx_flash = rx_flash = lv_tick_get() - 900;
    else {
        if(state.tx != previous.tx) tx_flash = lv_tick_get();
        if(state.rx != previous.rx) rx_flash = lv_tick_get();
    }
    lv_obj_set_style_line_color(header_tx, lv_color_hex(lv_tick_elaps(tx_flash) < 900 ? GREEN : MUTED), 0);
    lv_obj_set_style_line_color(header_rx, lv_color_hex(lv_tick_elaps(rx_flash) < 900 ? GREEN : MUTED), 0);
    refresh_visible_pages();
    update_chat_clear_result();
    bool stopped = !state.active && !state.busy;
    bool saving = state.config_status == MESH_CONFIG_SAVING || state.config_status == MESH_CONFIG_VERIFYING;
    enabled(start_button, backend && !state.busy && !saving && (!state.active || state.config_ready)); enabled(stop_button, backend && !stopped);
    enabled(connect_button, backend && stopped && !saving);
    update_send_button(); enabled(announce_button, state.active && state.config_ready && !state.busy && !saving);
    lv_label_set_text(start_caption, saving ? "Saving..." : state.active ? (state.config_ready ? "Apply" : "Reading...") : "Connect");
    lv_obj_t * fields[] = {host, port, region, modem_preset, node_name, short_name, channel, key, slot, frequency_offset, frequency_override, power, hops, role, tx_enabled};
    for(unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) enabled(fields[i], backend && !state.busy && !saving);
    /* The daemon sends its current Config and primary Channel as separate
     * FromRadio records. Reflect them once after the initial sync; edits stay
     * in the form until the user presses Apply. */
    if(!state.active || state.config_revision != radio_loaded_revision) radio_loaded = false;
    if(state.active && state.config_ready && !saving && !radio_dirty && !radio_loaded && lv_obj_is_hidden(keyboard)) {
        mesh_config_t config; mesh_backend_config(backend, &config);
        bool identity_draft = false;
        if(state.identity_default && state.self && state.self != MESH_BROADCAST_NODE &&
           state.config_status != MESH_CONFIG_MISMATCH) {
            char default_name[40], default_short[5];
            snprintf(default_short, sizeof(default_short), "%04lx", (unsigned long)(state.self & 0xffffu));
            snprintf(default_name, sizeof(default_name), "Meshtastic %s", default_short);
            identity_draft = strcmp(config.name, default_name) || strcmp(config.short_name, default_short);
            snprintf(config.name, sizeof(config.name), "%s", default_name);
            snprintf(config.short_name, sizeof(config.short_name), "%s", default_short);
        }
        radio_updating = true;
        lv_dropdown_set_selected(region, region_index(config.region));
        lv_dropdown_set_selected(modem_preset, config.modem_preset);
        lv_dropdown_set_selected(power, config.power >= 0 && config.power <= 36 ? (unsigned)config.power : 0);
        lv_dropdown_set_selected(hops, config.hops <= 7 ? config.hops : 3);
        lv_dropdown_set_selected(role, role_index(config.role));
        lv_dropdown_set_selected(tx_enabled, config.tx_enabled ? 0 : 1);
        char slot_text[8]; snprintf(slot_text, sizeof(slot_text), "%u", config.slot); lv_textarea_set_text(slot, slot_text);
        char offset_text[24], override_text[24]; snprintf(offset_text, sizeof(offset_text), "%.3f", (double)config.frequency_offset); snprintf(override_text, sizeof(override_text), "%.3f", (double)config.override_frequency); lv_textarea_set_text(frequency_offset, offset_text); lv_textarea_set_text(frequency_override, override_text);
        lv_textarea_set_text(node_name, config.name); lv_textarea_set_text(short_name, config.short_name);
        lv_textarea_set_text(channel, config.channel); lv_textarea_set_text(key, config.key);
        radio_dirty = identity_draft; // Form suggestion only; Apply performs the actual device write.
        radio_loaded = true;
        radio_updating = false;
        radio_loaded_revision = state.config_revision;
        update_frequency_label();
    }
    const char * save_text = "Reading device settings...";
    switch(state.config_status) {
        case MESH_CONFIG_SAVING: save_text = "Sending settings..."; break;
        case MESH_CONFIG_VERIFYING: save_text = "Waiting for device readback..."; break;
        case MESH_CONFIG_VERIFIED: save_text = "Configuration saved and verified"; break;
        case MESH_CONFIG_ADJUSTED:
            save_text = state.config_detail[0] ? state.config_detail : "Device applied settings with adjustments";
            break;
        case MESH_CONFIG_MISMATCH:
            save_text = state.config_detail[0] ? state.config_detail : "Device values differ. Review settings.";
            break;
        case MESH_CONFIG_UNCONFIRMED: save_text = "Save unconfirmed. Reconnect and review device settings."; break;
        default:
            if(state.config_ready) save_text = "Device settings loaded";
            else if(!state.active) save_text = "Offline. Showing last known settings.";
            break;
    }
    char draft_save_text[256];
    if(radio_dirty) {
        if(state.config_detail[0] && (state.config_status == MESH_CONFIG_ADJUSTED || state.config_status == MESH_CONFIG_MISMATCH)) {
            snprintf(draft_save_text, sizeof(draft_save_text), "Unsaved changes\n%s", state.config_detail);
            save_text = draft_save_text;
        } else save_text = "Unsaved changes";
    }
    else if(state.cache_error && !saving) save_text = "Device settings read. Local cache could not be written.";
    if(strcmp(lv_label_get_text(radio_save_status), save_text)) {
        lv_label_set_text(radio_save_status, save_text);
        lv_obj_scroll_to_y(lv_obj_get_parent(radio_save_status), 0, LV_ANIM_OFF);
    }
    lv_obj_set_style_text_color(radio_save_status,
        lv_color_hex(state.cache_error || state.config_status == MESH_CONFIG_MISMATCH ||
                     state.config_status == MESH_CONFIG_UNCONFIRMED ? RED :
                     state.config_status == MESH_CONFIG_ADJUSTED ? MUTED : GREEN), 0);
    update_settings_summaries();
    lv_obj_set_hidden(notice, !lv_obj_is_hidden(keyboard) ||
        lv_tabview_get_tab_active(tabview) == 2 ||
        (lv_tabview_get_tab_active(tabview) == 0 && !state.error && !state.history_error && state.active && state.config_ready));
    previous = state;
}
static lv_obj_t * dropdown(lv_obj_t * parent, const char * caption, const char * options, unsigned selection) {
    label(parent, caption, MUTED); lv_obj_t * obj = lv_dropdown_create(parent);
    lv_obj_set_width(obj, lv_pct(100)); lv_obj_set_style_min_height(obj, 44, 0);
    lv_dropdown_set_options(obj, options); lv_dropdown_set_selected(obj, selection);
    /* Native dropdown rows are text lines. Give each a finger-sized target,
     * with matching spacing for the normal, pressed and selected rendering. */
    lv_obj_t * list = lv_dropdown_get_list(obj);
    int32_t line_height = lv_font_get_line_height(lv_obj_get_style_text_font(list, LV_PART_MAIN));
    int32_t spacing = line_height < 44 ? 44 - line_height : 0;
    lv_obj_set_style_text_line_space(list, spacing, LV_PART_MAIN);
    lv_obj_set_style_text_line_space(list, spacing, LV_PART_SELECTED);
    lv_obj_set_style_pad_ver(list, spacing / 2 + 4, 0);
    lv_obj_set_scroll_elastic(list, false);
    lv_obj_set_scroll_chain(list, false);
    return obj;
}
static void show_settings(int section) {
    if(section < -1 || section >= SETTINGS_COUNT) return;
    close_activity();
    close_map_download();
    bool was_adjusting = adjusting_tab_layout; adjusting_tab_layout = true;
    if(settings_section == -1) settings_home_scroll = lv_obj_get_scroll_y(settings_home);
    /* Forms stay alive so drafts and their scroll position survive navigation. */
    if(keyboard) hide_keyboard();
    settings_section = section;
    lv_obj_set_hidden(settings_home, section != -1);
    lv_obj_set_hidden(settings_back, section == -1);
    lv_label_set_text(settings_title, section == -1 ? "Settings" : settings_titles[section]);
    for(unsigned i = 0; i < SETTINGS_COUNT; ++i) lv_obj_set_hidden(settings_sections[i], section != (int)i);
    if(section == -1) {
        lv_obj_update_layout(settings_home);
        lv_obj_scroll_to_y(settings_home, settings_home_scroll, LV_ANIM_OFF);
    }
    lv_tabview_set_active(tabview, 3, LV_ANIM_OFF);
    adjusting_tab_layout = was_adjusting;
}
static void settings_open_clicked(lv_event_t * e) { show_settings((int)(intptr_t)lv_event_get_user_data(e)); }
static void settings_back_clicked(lv_event_t * e) { LV_UNUSED(e); show_settings(-1); }
static void activity_close_clicked(lv_event_t * e) { LV_UNUSED(e); close_activity(); }
static void activity_clicked(lv_event_t * e) {
    LV_UNUSED(e);
    close_map_download();
    bool opening = lv_obj_is_hidden(activity_popup);
    if(opening && keyboard && !lv_obj_is_hidden(keyboard)) hide_keyboard();
    lv_obj_set_hidden(activity_popup, !opening);
    if(opening) { lv_obj_scroll_to_y(activity_popup, 0, LV_ANIM_OFF); lv_obj_move_foreground(activity_popup); }
}
static void settings_resized(lv_event_t * e) {
    LV_UNUSED(e);
    bool stacked = lv_obj_get_content_width(pages[3]) < 460;
    for(unsigned i = 0; i < sizeof(settings_rows) / sizeof(settings_rows[0]); ++i) {
        lv_obj_t * r = settings_rows[i];
        if(!r) continue;
        lv_obj_set_flex_flow(r, stacked ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_row(r, 10, 0);
        for(uint32_t j = 0; j < lv_obj_get_child_count(r); ++j) {
            lv_obj_t * column = lv_obj_get_child(r, (int32_t)j);
            lv_obj_set_width(column, stacked ? lv_pct(100) : 0);
            lv_obj_set_flex_grow(column, stacked ? 0 : 1);
        }
    }
}
static void settings_summary(unsigned index, const char * text) {
    if(strcmp(lv_label_get_text(settings_summaries[index]), text)) lv_label_set_text(settings_summaries[index], text);
}
static void update_settings_summaries(void) {
    char text[160], selected[48], preset[48];
    snprintf(text, sizeof(text), "%s / %s", lv_textarea_get_text(node_name), lv_textarea_get_text(short_name));
    settings_summary(SETTINGS_DEVICE, text);
    lv_dropdown_get_selected_str(region, selected, sizeof(selected));
    lv_dropdown_get_selected_str(modem_preset, preset, sizeof(preset));
    snprintf(text, sizeof(text), "%s / %s", selected, preset); settings_summary(SETTINGS_LORA, text);
    const char * name = lv_textarea_get_text(channel);
    settings_summary(SETTINGS_CHANNEL, name[0] ? name : "Default channel");
    settings_summary(SETTINGS_ADVANCED, "Frequency, calibration and power");
    settings_summary(SETTINGS_CONNECTION, state.busy ? "Connecting to this device..." :
        state.active ? (state.config_ready ? "Online / local device" : "Reading device settings...") : "Offline / local device");
}
static void create_settings_category(unsigned index, const char * symbol) {
    lv_obj_t * entry = lv_button_create(settings_home); settings_entries[index] = entry;
    lv_obj_set_size(entry, lv_pct(100), LV_SIZE_CONTENT); lv_obj_set_style_min_height(entry, 76, 0);
    lv_obj_set_style_pad_all(entry, 12, 0); lv_obj_set_style_pad_column(entry, 12, 0);
    lv_obj_set_style_bg_color(entry, lv_color_hex(PAPER), 0); lv_obj_set_style_shadow_width(entry, 0, 0);
    lv_obj_set_style_radius(entry, 12, 0); lv_obj_set_style_border_width(entry, 1, 0);
    lv_obj_set_style_border_color(entry, lv_color_hex(LINE), 0);
    lv_obj_set_flex_flow(entry, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(entry, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(entry, settings_open_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)index);
    lv_obj_t * icon = label(entry, symbol, GREEN); lv_obj_set_size(icon, 40, 40);
    lv_obj_set_style_bg_color(icon, lv_color_hex(SOFT), 0); lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(icon, 12, 0); lv_obj_set_style_pad_top(icon, 12, 0); lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t * info = form_column(entry);
    lv_obj_t * title = label(info, settings_titles[index], INK); lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    settings_summaries[index] = label(info, "", MUTED); lv_label_set_long_mode(settings_summaries[index], LV_LABEL_LONG_DOT);
    lv_obj_t * arrow = label(entry, LV_SYMBOL_RIGHT, MUTED); lv_obj_set_width(arrow, 10);
    bubble_clicks(entry);
}
static bool region_radio_params(unsigned value, double * start, double * end,
                                double * spacing, double * padding, bool * wide_lora) {
    *spacing = 0.0;
    *padding = 0.0;
    *wide_lora = false;
    switch(value) {
        case 1: case 26: *start = 902.0; *end = 928.0; return true;
        case 2: *start = 433.0; *end = 434.0; return true;
        case 3: *start = 869.4; *end = 869.65; return true;
        case 4: *start = 470.0; *end = 510.0; return true;
        case 5: *start = 920.5; *end = 923.5; return true;
        case 6: *start = 915.0; *end = 928.0; return true;
        case 7: *start = 920.0; *end = 923.0; return true;
        case 8: case 12: *start = 920.0; *end = 925.0; return true;
        case 9: *start = 868.7; *end = 869.2; return true;
        case 10: *start = 865.0; *end = 867.0; return true;
        case 11: *start = 864.0; *end = 868.0; return true;
        case 13: *start = 2400.0; *end = 2483.5; *wide_lora = true; return true;
        case 14: *start = 433.05; *end = 434.79; return true;
        case 15: *start = 868.0; *end = 868.6; return true;
        case 16: *start = 433.0; *end = 435.0; return true;
        case 17: *start = 919.0; *end = 923.0; return true;
        case 18: *start = 917.0; *end = 925.0; return true;
        case 19: *start = 433.0; *end = 434.7; return true;
        case 20: *start = 868.0; *end = 869.4; return true;
        case 21: *start = 915.0; *end = 918.0; return true;
        case 22: *start = 433.0; *end = 434.7; return true;
        case 23: *start = 433.0; *end = 434.5; return true;
        case 24: *start = 863.0; *end = 870.0; return true;
        case 25: *start = 865.0; *end = 868.0; return true;
        case 27: *start = 144.0; *end = 146.0; *padding = 0.0022; return true;
        case 28: *start = 144.0; *end = 148.0; *padding = 0.0022; return true;
        case 29: *start = 865.6; *end = 867.6; *spacing = 0.4; *padding = 0.0375; return true;
        /* EU_874 and EU_917 have enum values in this protobuf, but this
         * firmware's RadioInterface has no region profiles for them. */
        case 32: *start = 869.4; *end = 869.65; *padding = 0.0104; return true;
        case 33: *start = 144.0; *end = 148.0; *padding = 0.0022; return true;
        case 34: *start = 430.0; *end = 440.0; *padding = 0.01875; return true;
        case 35: *start = 420.0; *end = 450.0; *padding = 0.01875; return true;
        case 36: *start = 430.0; *end = 450.0; *padding = 0.01875; return true;
        case 37: *start = 220.0; *end = 225.0; *padding = 0.01875; return true;
        default: return false;
    }
}
static double modem_bandwidth(unsigned preset, bool wide_lora) {
    switch(preset) {
        case 8: case 16: return wide_lora ? 1625.0 : 500.0;
        case 6: case 4: case 5: return wide_lora ? 812.5 : 250.0;
        case 3: return wide_lora ? 812.5 : 250.0;
        case 9: return wide_lora ? 1625.0 : 500.0;
        case 7: case 1: return wide_lora ? 406.25 : 125.0;
        case 10: case 11: return 125.0;
        case 12: case 13: return 62.5;
        case 14: case 15: return 15.6;
        default: return wide_lora ? 812.5 : 250.0;
    }
}
static void update_frequency_label(void) {
    if(!frequency_label || !region || !modem_preset || !slot) return;
    unsigned region_value_selected = region_value(lv_dropdown_get_selected(region));
    unsigned preset = lv_dropdown_get_selected(modem_preset);
    unsigned channel_num = (unsigned)strtoul(lv_textarea_get_text(slot), NULL, 10);
    double offset = frequency_offset ? strtod(lv_textarea_get_text(frequency_offset), NULL) : 0.0;
    double override = frequency_override ? strtod(lv_textarea_get_text(frequency_override), NULL) : 0.0;
    if(override > 0.0) {
        lv_label_set_text_fmt(frequency_label, "Radio frequency: override %.3f MHz", override + offset);
        return;
    }
    double start, end, spacing, padding;
    bool wide_lora;
    if(!region_radio_params(region_value_selected, &start, &end, &spacing, &padding, &wide_lora)) {
        lv_label_set_text(frequency_label, "Radio frequency: daemon controlled");
        return;
    }
    double bandwidth = modem_bandwidth(preset, wide_lora);
    if(channel_num == 0) {
        lv_label_set_text_fmt(frequency_label, "Radio frequency: automatic (%g-%g MHz)", start, end);
        return;
    }
    double slot_width = spacing + padding * 2.0 + bandwidth / 1000.0;
    unsigned slot_count = (unsigned)floor((end - start + spacing) / slot_width + 0.5);
    double frequency = start + bandwidth / 2000.0 + padding + ((double)channel_num - 1.0) * slot_width + offset;
    if(frequency < start || frequency > end) {
        lv_label_set_text_fmt(frequency_label, "Radio frequency: slot %u outside %g-%g MHz (max %u)", channel_num, start, end, slot_count);
        return;
    }
    lv_label_set_text_fmt(frequency_label, "Radio frequency: %.3f MHz", frequency);
}
void app_ui_create(mesh_backend_t * value) {
    chat_visible_limit = CHAT_PAGE_SIZE; history_prepend_pending = false;
    memset(chats, 0, sizeof(chats)); chat_count = 0; active_chat = -1;
    chat_section = CHAT_HOME; memset(chat_list_scroll, 0, sizeof(chat_list_scroll));
    settings_section = -1; settings_home_scroll = 0;
    adjusting_tab_layout = false;
    selected_node = 0; node_list_dirty = node_detail_dirty = chat_list_dirty = messages_dirty = true; rendering_messages = false; follow_messages = true;
    map_center_valid = false; map_zoom = 2; map_view_error = false;
    map_rendering = map_pan_pending = map_bounding_scroll = false; map_dirty = true; map_loaded_zoom = 0; map_tiles_mask = 0; map_selected_node = 0;
    map_columns = map_rows = 0; map_tile_pitch = MAP_TILE_SIZE;
    map_pinching = false;
    backend = value; exiting = false; radio_dirty = false; radio_loaded = false; radio_updating = false; radio_loaded_revision = 0; auto_connect = true; reconnect_ticks = 0; layout_orientation_valid = false; layout_wide = false; map_download_was_active = false; map_downloader = mesh_map_downloader_create(); memset(&previous, 0, sizeof(previous));
    mesh_config_t config; mesh_backend_config(backend, &config);
    screen = lv_screen_active(); lv_obj_clean(screen); plain(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(BG), 0); lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(INK), 0); lv_obj_set_style_pad_row(screen, 0, 0); lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
    group = lv_group_create(); lv_group_set_default(group);
    for(lv_indev_t * d = lv_indev_get_next(NULL); d; d = lv_indev_get_next(d)) {
        if(lv_indev_get_type(d) == LV_INDEV_TYPE_KEYPAD || lv_indev_get_type(d) == LV_INDEV_TYPE_ENCODER) lv_indev_set_group(d, group);
        if(lv_indev_get_type(d) == LV_INDEV_TYPE_KEYPAD) lv_indev_add_event_cb(d, external_keyboard_event, LV_EVENT_KEY, NULL);
        if(lv_indev_get_type(d) == LV_INDEV_TYPE_POINTER) {
            /* The Wayland backend uses 5 px, so ordinary finger drift starts
             * scrolling and dropdown RELEASED never commits the selection. */
            lv_indev_set_scroll_limit(d, 12);
            lv_indev_add_event_cb(d, activity_pointer_event, LV_EVENT_PRESSED, NULL);
        }
    }
    lv_obj_t * header = row(screen); app_header = header; lv_obj_set_height(header, 60); lv_obj_set_style_pad_hor(header, 16, 0);
    lv_obj_t * title = label(header, "Meshtastic", INK); header_title = title; lv_obj_set_width(title, 0); lv_obj_set_flex_grow(title, 1);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    header_activity = button(header, "", activity_clicked, NULL); lv_obj_clean(header_activity);
    lv_obj_set_size(header_activity, 40, 44); lv_obj_set_flex_grow(header_activity, 0);
    lv_obj_set_style_bg_opa(header_activity, LV_OPA_TRANSP, 0);
    static const lv_point_precise_t tx_arrow[] = {{1,8},{6,3},{11,8},{6,3},{6,25}};
    static const lv_point_precise_t rx_arrow[] = {{1,20},{6,25},{11,20},{6,25},{6,3}};
    header_tx = lv_line_create(header_activity); lv_line_set_points(header_tx, tx_arrow, 5); lv_obj_set_pos(header_tx, 2, 2);
    header_rx = lv_line_create(header_activity); lv_line_set_points(header_rx, rx_arrow, 5); lv_obj_set_pos(header_rx, 18, 2);
    lv_obj_set_style_line_width(header_tx, 2, 0); lv_obj_set_style_line_rounded(header_tx, true, 0);
    lv_obj_set_style_line_width(header_rx, 2, 0); lv_obj_set_style_line_rounded(header_rx, true, 0);
    bubble_clicks(header_activity);
    header_device = button(header, "", activity_clicked, NULL); lv_obj_clean(header_device);
    lv_obj_set_size(header_device, 124, 48); lv_obj_set_flex_grow(header_device, 0);
    lv_obj_set_style_bg_opa(header_device, LV_OPA_TRANSP, 0);
    lv_obj_set_flex_flow(header_device, LV_FLEX_FLOW_ROW); lv_obj_set_style_pad_column(header_device, 8, 0);
    lv_obj_set_flex_align(header_device, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    header_link = lv_obj_create(header_device); plain(header_link); lv_obj_set_size(header_link, 32, 32);
    lv_obj_set_style_bg_color(header_link, lv_color_hex(SOFT), 0); lv_obj_set_style_bg_opa(header_link, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(header_link, LV_RADIUS_CIRCLE, 0);
    /* Small chain outline, drawn with LVGL lines in the existing green palette. */
    static const lv_point_precise_t chain_upper[] = {{13,9},{17,5},{21,5},{24,8},{24,12},{18,18},{14,18},{11,15}};
    static const lv_point_precise_t chain_lower[] = {{13,17},{9,21},{5,21},{2,18},{2,14},{8,8},{12,8},{15,11}};
    static const lv_point_precise_t chain_join[] = {{9,17},{17,9}};
    const lv_point_precise_t * chains[] = {chain_upper, chain_lower, chain_join};
    for(unsigned i = 0; i < 3; ++i) {
        header_link_lines[i] = lv_line_create(header_link);
        lv_line_set_points(header_link_lines[i], chains[i], i == 2 ? 2 : 8);
        lv_obj_set_pos(header_link_lines[i], 3, 3);
        lv_obj_set_style_line_width(header_link_lines[i], 2, 0);
        lv_obj_set_style_line_rounded(header_link_lines[i], true, 0);
        lv_obj_set_style_line_color(header_link_lines[i], lv_color_hex(GREEN), 0);
    }
    header_link_symbol = label(header_link, LV_SYMBOL_CLOSE, RED); lv_obj_set_width(header_link_symbol, LV_SIZE_CONTENT); lv_obj_center(header_link_symbol);
    lv_obj_t * header_identity = form_column(header_device); lv_obj_set_style_pad_row(header_identity, 1, 0);
    device_avatar = label(header_identity, "ME", INK); lv_obj_set_style_text_font(device_avatar, &lv_font_montserrat_20, 0);
    lv_label_set_long_mode(device_avatar, LV_LABEL_LONG_DOT);
    header_status = label(header_identity, "Offline", RED);
    bubble_clicks(header_device);
    body = lv_obj_create(screen); plain(body); lv_obj_set_width(body, lv_pct(100)); lv_obj_set_height(body, 0); lv_obj_set_flex_grow(body, 1);
    workspace = panel(body); lv_obj_set_scrollable(workspace, false);
    workspace_content = lv_obj_create(workspace); plain(workspace_content); lv_obj_set_width(workspace_content, lv_pct(100)); lv_obj_set_height(workspace_content, 0); lv_obj_set_flex_grow(workspace_content, 1); lv_obj_set_flex_flow(workspace_content, LV_FLEX_FLOW_COLUMN);
    notice = label(workspace_content, "", MUTED);
    lv_obj_set_height(notice, 32); lv_label_set_long_mode(notice, LV_LABEL_LONG_DOT);
    tabview = lv_tabview_create(workspace_content);
    lv_obj_add_event_cb(tabview, tab_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_set_style_bg_color(tabview, lv_color_hex(PAPER), 0); lv_obj_set_style_bg_opa(tabview, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(tabview, false);
    /* The tabview's child content actually moves the pages. Disabling only
     * the wrapper still lets focus restoration/scroll animations switch tabs
     * during ordinary clicks. Keep page changes explicit; nested lists and
     * the map retain their own scrolling. set_active still works normally. */
    lv_obj_set_scrollable(lv_tabview_get_content(tabview), false);
    lv_obj_set_style_border_width(tabview, 0, 0); lv_obj_set_style_pad_all(tabview, 0, 0);
    pages[0] = lv_tabview_add_tab(tabview, "Chat");
    pages[1] = lv_tabview_add_tab(tabview, "Nodes");
    pages[2] = lv_tabview_add_tab(tabview, "Map");
    pages[3] = lv_tabview_add_tab(tabview, "Settings");
    for(unsigned i = 0; i < 4; ++i) {
        plain(pages[i]); lv_obj_set_flex_flow(pages[i], LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(pages[i], 10, 0);
        /* Landscape stacks tab pages vertically. A list reaching its end or
         * a small upward movement on a card must not scroll into another tab. */
        lv_obj_set_scroll_chain_ver(pages[i], false);
    }
    tabbar = lv_tabview_get_tab_bar(tabview);
    lv_obj_set_style_bg_color(tabbar, lv_color_hex(TAB_BAR), 0); lv_obj_set_style_bg_opa(tabbar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(tabbar, lv_color_hex(LINE), 0); lv_obj_set_style_border_width(tabbar, 1, 0);
    lv_obj_set_style_pad_all(tabbar, 6, 0); lv_obj_set_style_radius(tabbar, 14, 0);
    lv_obj_set_scrollable(tabbar, false); lv_obj_set_scrollbar_mode(tabbar, LV_SCROLLBAR_MODE_OFF);
    for(unsigned i = 0; i < 4; ++i) {
        lv_obj_t * tab_button = lv_tabview_get_tab_button(tabview, (int32_t)i);
        lv_obj_add_event_cb(tab_button, tab_clicked, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        lv_obj_set_style_bg_color(tab_button, lv_color_hex(TAB_BAR), 0);
        lv_obj_set_style_bg_color(tab_button, lv_color_hex(TAB_TINT), LV_STATE_CHECKED);
        lv_obj_set_style_text_color(tab_button, lv_color_hex(MUTED), 0);
        lv_obj_set_style_text_color(tab_button, lv_color_hex(TAB_BLUE), LV_STATE_CHECKED);
        lv_obj_set_style_border_width(tab_button, 0, 0);
        lv_obj_set_style_radius(tab_button, 12, 0);
        lv_obj_set_style_pad_all(tab_button, 0, 0); lv_obj_set_style_pad_row(tab_button, 2, 0);
        lv_obj_set_flex_flow(tab_button, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(tab_button, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t * icon = lv_obj_create(tab_button); plain(icon); lv_obj_set_size(icon, 22, 22);
        lv_obj_set_clickable(icon, false); lv_obj_move_to_index(icon, 0);
        lv_obj_add_event_cb(icon, tab_icon_draw, LV_EVENT_DRAW_MAIN, (void *)(uintptr_t)i);
    }
    chat_home = lv_obj_create(pages[0]); plain(chat_home); lv_obj_set_size(chat_home, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(chat_home, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(chat_home, 12, 0);
    lv_obj_set_scrollable(chat_home, true); lv_obj_set_scroll_dir(chat_home, LV_DIR_VER);
    lv_obj_t * chats_heading = label(chat_home, "Messages", INK);
    lv_obj_set_style_text_font(chats_heading, &lv_font_montserrat_20, 0);
    lv_obj_t * categories = panel(chat_home); lv_obj_set_size(categories, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(categories, 0, 0); lv_obj_set_style_pad_row(categories, 0, 0); lv_obj_set_scrollable(categories, false);
    create_chat_category(categories, 0, "Channels", LV_SYMBOL_LIST);
    create_chat_category(categories, 1, "Direct messages", LV_SYMBOL_ENVELOPE);
    chat_list_page = lv_obj_create(pages[0]); plain(chat_list_page); lv_obj_set_size(chat_list_page, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(chat_list_page, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(chat_list_page, 12, 0);
    lv_obj_set_hidden(chat_list_page, true);
    lv_obj_t * chat_actions = row(chat_list_page);
    lv_obj_t * list_back = button(chat_actions, LV_SYMBOL_LEFT, chats_back, NULL);
    lv_obj_set_width(list_back, 40); lv_obj_set_flex_grow(list_back, 0);
    chat_list_title = label(chat_actions, "Channels", INK); lv_obj_set_width(chat_list_title, 0); lv_obj_set_flex_grow(chat_list_title, 1);
    lv_obj_set_style_text_font(chat_list_title, &lv_font_montserrat_20, 0);
    contact_search = lv_textarea_create(chat_list_page); lv_obj_set_width(contact_search, lv_pct(100));
    lv_textarea_set_one_line(contact_search, true); lv_textarea_set_max_length(contact_search, 40);
    lv_textarea_set_placeholder_text(contact_search, "Find a contact"); lv_obj_set_hidden(contact_search, true);
    lv_obj_add_event_cb(contact_search, input_event, LV_EVENT_ALL, NULL);
    conversation_list = lv_obj_create(chat_list_page); plain(conversation_list); lv_obj_set_width(conversation_list, lv_pct(100));
    lv_obj_set_height(conversation_list, 0); lv_obj_set_flex_grow(conversation_list, 1);
    lv_obj_set_scrollable(conversation_list, true); lv_obj_set_scroll_dir(conversation_list, LV_DIR_VER);
    lv_obj_set_flex_flow(conversation_list, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(conversation_list, 8, 0);
    chat_thread = lv_obj_create(pages[0]); plain(chat_thread); lv_obj_set_size(chat_thread, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(chat_thread, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(chat_thread, 8, 0); lv_obj_set_hidden(chat_thread, true);
    lv_obj_t * conversation_header = row(chat_thread);
    lv_obj_t * back = button(conversation_header, LV_SYMBOL_LEFT, chats_back, NULL); lv_obj_set_width(back, 40); lv_obj_set_flex_grow(back, 0);
    chat_avatar = label(conversation_header, "#", GREEN); lv_obj_set_size(chat_avatar, 48, 48);
    lv_obj_set_style_bg_color(chat_avatar, lv_color_hex(SOFT), 0); lv_obj_set_style_bg_opa(chat_avatar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(chat_avatar, 16, 0); lv_obj_set_style_pad_top(chat_avatar, 15, 0); lv_obj_set_style_text_align(chat_avatar, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t * heading = form_column(conversation_header);
    chat_title = label(heading, "", INK); lv_label_set_long_mode(chat_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(chat_title, &lv_font_montserrat_20, 0);
    channel_label = label(heading, "", MUTED);
    chat_options = button(conversation_header, LV_SYMBOL_LIST, chat_options_clicked, NULL);
    lv_obj_set_size(chat_options, 40, 44); lv_obj_set_flex_grow(chat_options, 0);
    lv_obj_set_style_bg_color(chat_options, lv_color_hex(SOFT), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(chat_options, 0), lv_color_hex(GREEN), 0);
    log_list = lv_obj_create(chat_thread); plain(log_list); lv_obj_set_width(log_list, lv_pct(100)); lv_obj_set_height(log_list, 0);
    lv_obj_set_style_min_height(log_list, 24, 0);
    lv_obj_set_flex_grow(log_list, 1); lv_obj_set_scrollable(log_list, true); lv_obj_set_scroll_dir(log_list, LV_DIR_VER);
    lv_obj_set_flex_flow(log_list, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(log_list, 8, 0);
    lv_obj_add_event_cb(log_list, messages_scrolled, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(log_list, messages_scrolled, LV_EVENT_SCROLL_END, NULL);
    lv_obj_t * compose = row(chat_thread);
    input = lv_textarea_create(compose); lv_obj_set_width(input, 0); lv_obj_set_flex_grow(input, 1); lv_textarea_set_max_length(input, MESH_TEXT_MAX);
    lv_textarea_set_placeholder_text(input, "Message..."); lv_obj_add_event_cb(input, input_event, LV_EVENT_ALL, NULL);
    send_button = button(compose, LV_SYMBOL_UP, send_clicked, NULL); lv_obj_set_size(send_button, 52, 48); lv_obj_set_flex_grow(send_button, 0);
    byte_label = label(chat_thread, "0 / 220 bytes", MUTED);
    node_list_page = lv_obj_create(pages[1]); plain(node_list_page); lv_obj_set_size(node_list_page, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(node_list_page, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(node_list_page, 10, 0);
    node_heading = row(node_list_page);
    node_title = label(node_heading, "Nodes (0)", INK); lv_obj_set_style_text_font(node_title, &lv_font_montserrat_20, 0);
    lv_obj_set_width(node_title, 0); lv_obj_set_flex_grow(node_title, 1);
    announce_button = button(node_heading, LV_SYMBOL_REFRESH, announce_clicked, NULL);
    lv_obj_set_size(announce_button, 44, 44); lv_obj_set_flex_grow(announce_button, 0);
    lv_obj_set_style_radius(announce_button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(announce_button, lv_color_hex(SOFT), 0);
    lv_obj_set_style_bg_opa(announce_button, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(announce_button, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(announce_button, LV_OPA_TRANSP, LV_STATE_DISABLED);
    lv_obj_set_style_opa(announce_button, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_text_color(lv_obj_get_child(announce_button, 0), lv_color_hex(GREEN), 0);
    lv_obj_set_style_text_font(lv_obj_get_child(announce_button, 0), &lv_font_montserrat_20, 0);
    node_search = lv_textarea_create(node_list_page); lv_obj_set_width(node_search, lv_pct(100)); lv_textarea_set_one_line(node_search, true); lv_textarea_set_max_length(node_search, 40); lv_textarea_set_placeholder_text(node_search, "Find a node"); lv_obj_add_event_cb(node_search, input_event, LV_EVENT_ALL, NULL);
    node_list = lv_obj_create(node_list_page); plain(node_list); lv_obj_set_size(node_list, lv_pct(100), 0); lv_obj_set_flex_grow(node_list, 1);
    lv_obj_set_scrollable(node_list, true); lv_obj_set_scroll_dir(node_list, LV_DIR_VER); lv_obj_set_flex_flow(node_list, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(node_list, 10, 0);
    node_detail_page = lv_obj_create(pages[1]); plain(node_detail_page); lv_obj_set_size(node_detail_page, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(node_detail_page, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(node_detail_page, 10, 0); lv_obj_set_hidden(node_detail_page, true);
    lv_obj_t * node_nav = row(node_detail_page);
    lv_obj_t * node_back = button(node_nav, LV_SYMBOL_LEFT, nodes_back, NULL); lv_obj_set_width(node_back, 40); lv_obj_set_flex_grow(node_back, 0);
    node_detail_title = label(node_nav, "Node details", INK); lv_obj_set_width(node_detail_title, 0); lv_obj_set_flex_grow(node_detail_title, 1);
    lv_label_set_long_mode(node_detail_title, LV_LABEL_LONG_DOT); lv_obj_set_style_text_font(node_detail_title, &lv_font_montserrat_20, 0);
    node_detail_body = lv_obj_create(node_detail_page); plain(node_detail_body); lv_obj_set_size(node_detail_body, lv_pct(100), 0);
    lv_obj_set_flex_grow(node_detail_body, 1); lv_obj_set_scrollable(node_detail_body, true); lv_obj_set_scroll_dir(node_detail_body, LV_DIR_VER);
    lv_obj_set_flex_flow(node_detail_body, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(node_detail_body, 8, 0);
    lv_obj_set_scroll_chain(node_detail_body, false);
    lv_obj_t * node_hero = row(node_detail_body);
    node_detail_avatar = label(node_hero, "", INK); lv_obj_set_size(node_detail_avatar, 56, 56);
    lv_obj_set_style_radius(node_detail_avatar, LV_RADIUS_CIRCLE, 0); lv_obj_set_style_bg_opa(node_detail_avatar, LV_OPA_COVER, 0);
    lv_obj_set_style_text_align(node_detail_avatar, LV_TEXT_ALIGN_CENTER, 0); lv_obj_set_style_pad_top(node_detail_avatar, 19, 0);
    lv_obj_t * node_summary = form_column(node_hero);
    node_values[NODE_ID] = label(node_summary, "--", INK);
    node_values[NODE_ROLE] = label(node_summary, "--", MUTED);
    node_detail_hint = label(node_summary, "", MUTED);
    lv_obj_t * node_metrics = row(node_detail_body);
    node_detail_metric(node_metrics, NODE_BATTERY, "Battery");
    node_detail_metric(node_metrics, NODE_RSSI, "RSSI");
    node_detail_metric(node_metrics, NODE_SNR, "SNR");
    lv_obj_t * node_section = node_detail_section(NODE_MORE, "Details");
    node_detail_field(node_section, NODE_SHORT, "Short name"); node_detail_field(node_section, NODE_NUMBER, "Node number");
    node_detail_field(node_section, NODE_VOLTAGE, "Voltage");
    node_detail_field(node_section, NODE_HEARD, "Last heard"); node_detail_field(node_section, NODE_SOURCE, "Source");
    node_detail_field(node_section, NODE_CHANNEL, "Channel"); node_detail_field(node_section, NODE_HOPS, "Hops away");
    node_section = node_detail_section(NODE_POSITION, "Position");
    node_detail_field(node_section, NODE_LAT, "Latitude"); node_detail_field(node_section, NODE_LON, "Longitude");
    node_message_button = button(node_detail_page, "Direct message", node_message_clicked, NULL);
    lv_obj_set_width(node_message_button, lv_pct(100)); lv_obj_set_flex_grow(node_message_button, 0);
    /* Only the settings body scrolls. Navigation and the save action remain fixed. */
    lv_obj_t * settings_heading = row(pages[3]);
    settings_back = button(settings_heading, LV_SYMBOL_LEFT, settings_back_clicked, NULL);
    lv_obj_set_width(settings_back, 40); lv_obj_set_flex_grow(settings_back, 0); lv_obj_set_hidden(settings_back, true);
    settings_title = label(settings_heading, "Settings", INK);
    lv_obj_set_width(settings_title, 0); lv_obj_set_flex_grow(settings_title, 1);
    lv_obj_set_style_text_font(settings_title, &lv_font_montserrat_20, 0);
    settings_content = lv_obj_create(pages[3]); plain(settings_content);
    lv_obj_set_width(settings_content, lv_pct(100)); lv_obj_set_height(settings_content, 0); lv_obj_set_flex_grow(settings_content, 1);
    settings_home = lv_obj_create(settings_content); plain(settings_home); lv_obj_set_size(settings_home, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(settings_home, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(settings_home, 8, 0);
    lv_obj_set_scrollable(settings_home, true); lv_obj_set_scroll_dir(settings_home, LV_DIR_VER); lv_obj_set_scroll_chain(settings_home, false);
    const char * settings_icons[] = {LV_SYMBOL_EDIT, LV_SYMBOL_WIFI, LV_SYMBOL_LIST, LV_SYMBOL_SETTINGS, LV_SYMBOL_REFRESH};
    for(unsigned i = 0; i < SETTINGS_COUNT; ++i) {
        create_settings_category(i, settings_icons[i]);
        lv_obj_t * section = lv_obj_create(settings_content); plain(section); settings_sections[i] = section;
        lv_obj_set_size(section, lv_pct(100), lv_pct(100)); lv_obj_set_flex_flow(section, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(section, 10, 0); lv_obj_set_scrollable(section, true); lv_obj_set_scroll_dir(section, LV_DIR_VER);
        lv_obj_set_scroll_chain(section, false); lv_obj_set_hidden(section, true);
    }
    lv_obj_t * connection_section = form_section(settings_sections[SETTINGS_CONNECTION], "Local device");
    state_label = label(connection_section, "DAEMON OFFLINE", GREEN);
    connection_identity = label(connection_section, "Device ID unavailable", INK);
    radio_hint = label(connection_section, "Connecting automatically...", MUTED);
    metrics = label(connection_section, "0 nodes / TX 0 RX 0", MUTED);
    lv_obj_t * connection_actions = row(connection_section);
    connect_button = button(connection_actions, "Connect", connect_clicked, NULL);
    stop_button = button(connection_actions, "Disconnect", stop_clicked, NULL);
    label(connection_section, "Connects automatically when the app opens. Wi-Fi is not required for the local radio.", MUTED);
    lv_obj_t * connection_row = row(connection_section);
    host = field(form_column(connection_row), "meshtasticd host", config.host, sizeof(config.host) - 1);
    char port_text[16]; snprintf(port_text, sizeof(port_text), "%u", config.port);
    port = field(form_column(connection_row), "TCP API port", port_text, 5); lv_textarea_set_accepted_chars(port, "0123456789");
    /* This build targets a single host with the local SPI radio. Keep the
     * endpoint editable internally and overridable by environment variables,
     * but avoid spending screen space on it in normal settings. */
    lv_obj_set_hidden(connection_row, true);
    lv_obj_t * radio_section = form_section(settings_sections[SETTINGS_LORA], "Region and modem");
    lv_obj_t * radio_row = row(radio_section); settings_rows[0] = radio_row;
     region = dropdown(form_column(radio_row), "Region", "Unset\nUS\nEU_433\nEU_868\nCN\nJP\nANZ\nKR\nTW\nRU\nIN\nNZ_865\nTH\n2.4 GHz\nUA_433\nUA_868\nMY_433\nMY_919\nSG_923\nPH_433\nPH_868\nPH_915\nANZ_433\nKZ_433\nKZ_863\nNP_865\nBR_902\nITU1_2M\nITU2_2M\nITU3_2M\nITU1_70CM\nITU2_70CM\nITU3_70CM\nITU2_125CM\nEU_866\nEU_874\nEU_917\nEU_N_868", region_index(config.region)); lv_obj_add_event_cb(region, radio_dropdown_event, LV_EVENT_VALUE_CHANGED, NULL);
    modem_preset = dropdown(form_column(radio_row), "Modem preset", "LongFast\nLongSlow (legacy)\nVeryLongSlow (legacy)\nMediumSlow\nMediumFast\nShortSlow\nShortFast\nLongModerate\nShortTurbo\nLongTurbo\nLiteFast\nLiteSlow\nNarrowFast\nNarrowSlow\nTinyFast\nTinySlow\nMediumTurbo", config.modem_preset); lv_obj_add_event_cb(modem_preset, radio_dropdown_event, LV_EVENT_VALUE_CHANGED, NULL);
    frequency_label = label(radio_section, "Radio frequency: daemon controlled", MUTED);
    lv_obj_t * identity_section = form_section(settings_sections[SETTINGS_DEVICE], "Identity");
    lv_obj_t * identity_row = row(identity_section); settings_rows[1] = identity_row;
    node_name = field(form_column(identity_row), "Node name", config.name, sizeof(config.name) - 1);
    short_name = field(form_column(identity_row), "Short name", config.short_name, sizeof(config.short_name) - 1);
    lv_obj_t * channel_section = form_section(settings_sections[SETTINGS_CHANNEL], "Name and encryption");
    lv_obj_t * channel_row = row(channel_section); settings_rows[2] = channel_row;
    channel = field(form_column(channel_row), "Primary channel name", config.channel, sizeof(config.channel) - 1);
    key = field(form_column(channel_row), "Channel key (Base64)", config.key, sizeof(config.key) - 1);
    label(channel_section, "Use AQ== for the public default key, or enter the same Base64 key on every node.", MUTED);
    char value_text[16]; snprintf(value_text, sizeof(value_text), "%u", config.slot);
    lv_obj_t * advanced_section = form_section(settings_sections[SETTINGS_ADVANCED], "Frequency and power");
    lv_obj_t * advanced_row = row(advanced_section); settings_rows[3] = advanced_row;
    slot = field(form_column(advanced_row), "Frequency Slot (0 = auto)", value_text, 3); lv_textarea_set_accepted_chars(slot, "0123456789");
    char offset_text[24], override_text[24]; snprintf(offset_text, sizeof(offset_text), "%.3f", (double)config.frequency_offset); snprintf(override_text, sizeof(override_text), "%.3f", (double)config.override_frequency);
    lv_obj_t * frequency_row = row(advanced_section); settings_rows[4] = frequency_row;
    frequency_offset = field(form_column(frequency_row), "Frequency offset (MHz)", offset_text, 16); lv_textarea_set_accepted_chars(frequency_offset, "0123456789.-");
    frequency_override = field(form_column(frequency_row), "Frequency override (MHz, 0 = off)", override_text, 16); lv_textarea_set_accepted_chars(frequency_override, "0123456789.");
    label(advanced_section, "Offset corrects crystal calibration. Override is for advanced or licensed use; meshtasticd still checks the radio configuration.", MUTED);
    power = dropdown(form_column(advanced_row), "TX power (dBm, 0 = max)", "Auto\n1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n13\n14\n15\n16\n17\n18\n19\n20\n21\n22\n23\n24\n25\n26\n27\n28\n29\n30\n31\n32\n33\n34\n35\n36", config.power >= 0 && config.power <= 36 ? (unsigned)config.power : 0); lv_obj_add_event_cb(power, radio_dropdown_event, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_t * device_section = form_section(settings_sections[SETTINGS_LORA], "Transmission");
    lv_obj_t * device_row = row(device_section); settings_rows[5] = device_row;
    hops = dropdown(form_column(device_row), "Hop limit", "0\n1\n2\n3\n4\n5\n6\n7", config.hops <= 7 ? config.hops : 3); lv_obj_add_event_cb(hops, radio_dropdown_event, LV_EVENT_VALUE_CHANGED, NULL);
    role = dropdown(identity_section, "Device role", "Client\nClient Mute\nRouter\nRouter Client (legacy)\nRepeater (legacy)\nTracker\nSensor\nTAK\nClient Hidden\nLost and Found\nTAK Tracker\nRouter Late\nClient Base", role_index(config.role)); lv_obj_add_event_cb(role, radio_dropdown_event, LV_EVENT_VALUE_CHANGED, NULL);
    tx_enabled = dropdown(form_column(device_row), "Transmit", "Enabled\nDisabled", config.tx_enabled ? 0 : 1); lv_obj_add_event_cb(tx_enabled, radio_dropdown_event, LV_EVENT_VALUE_CHANGED, NULL);
    label(settings_sections[SETTINGS_DEVICE], "Names are shared with other nodes. Returning to Settings keeps your edits until you tap Apply.", MUTED);
    label(settings_sections[SETTINGS_LORA], "Use the region for your location. Applying radio changes may restart the device.", MUTED);
    settings_footer = lv_obj_create(pages[3]); plain(settings_footer); lv_obj_set_size(settings_footer, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(settings_footer, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(settings_footer, 6, 0);
    /* Preserve readback details on small screens without moving Apply or the tabs
     * off screen. Long results wrap and can be scrolled within this bounded area. */
    lv_obj_t * save_details = lv_obj_create(settings_footer); plain(save_details);
    lv_obj_set_size(save_details, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(save_details, 80, 0);
    lv_obj_set_scrollable(save_details, true); lv_obj_set_scroll_dir(save_details, LV_DIR_VER);
    lv_obj_set_scroll_chain(save_details, false); lv_obj_set_scroll_elastic(save_details, false);
    radio_save_status = label(save_details, "Reading device settings...", GREEN);
    lv_label_set_long_mode(radio_save_status, LV_LABEL_LONG_WRAP);
    start_button = button(settings_footer, "Connect", start_clicked, NULL); start_caption = lv_obj_get_child(start_button, 0);
    lv_obj_set_width(start_button, lv_pct(100)); lv_obj_set_height(start_button, 40); lv_obj_set_flex_grow(start_button, 0);
    lv_obj_add_event_cb(pages[3], settings_resized, LV_EVENT_SIZE_CHANGED, NULL);
    lv_obj_set_style_pad_row(pages[2], 6, 0);
    map_view = lv_obj_create(pages[2]); plain(map_view);
    lv_obj_set_size(map_view, lv_pct(100), 0); lv_obj_set_flex_grow(map_view, 1);
    map_surface = lv_obj_create(map_view); plain(map_surface); lv_obj_set_size(map_surface, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(map_surface, lv_color_hex(0xEAF1ED), 0); lv_obj_set_style_bg_opa(map_surface, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(map_surface, lv_color_hex(LINE), 0); lv_obj_set_style_border_width(map_surface, 1, 0); lv_obj_set_style_radius(map_surface, 12, 0);
    lv_obj_set_style_pad_all(map_surface, 0, 0); lv_obj_set_scrollable(map_surface, true); lv_obj_set_scroll_dir(map_surface, LV_DIR_ALL); lv_obj_set_scrollbar_mode(map_surface, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_chain(map_surface, false);
    lv_obj_set_scroll_elastic(map_surface, false);
    lv_obj_set_gesture_bubble(map_surface, false);
    lv_obj_add_event_cb(map_surface, map_scrolled, LV_EVENT_SCROLL_END, NULL);
    lv_obj_add_event_cb(map_surface, map_bound_scroll, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(map_surface, map_resized, LV_EVENT_SIZE_CHANGED, NULL);
    /* Controls are siblings of the scrolling surface: panning and replacing
     * tile widgets must never move or destroy them. */
    map_download_toggle = map_tool_button(map_view, LV_SYMBOL_DOWNLOAD " Offline maps", 148, map_download_panel_clicked, NULL);
    lv_obj_align(map_download_toggle, LV_ALIGN_TOP_LEFT, 8, 8);
    map_fit = map_tool_button(map_view, LV_SYMBOL_GPS " All nodes", 120, map_fit_clicked, NULL);
    lv_obj_align(map_fit, LV_ALIGN_TOP_LEFT, 8, 60);
    map_zoom_controls = panel(map_view); lv_obj_set_size(map_zoom_controls, 46, LV_SIZE_CONTENT);
    lv_obj_set_scrollable(map_zoom_controls, false); lv_obj_set_style_pad_all(map_zoom_controls, 0, 0);
    lv_obj_set_style_pad_row(map_zoom_controls, 0, 0); lv_obj_align(map_zoom_controls, LV_ALIGN_TOP_RIGHT, -8, 8);
    map_zoom_in = map_tool_button(map_zoom_controls, LV_SYMBOL_PLUS, lv_pct(100), map_zoom_clicked, (void *)(intptr_t)1);
    lv_obj_set_style_border_width(map_zoom_in, 0, 0);
    map_zoom_label = label(map_zoom_controls, "Z2", MUTED); lv_obj_set_height(map_zoom_label, 22);
    lv_obj_set_style_text_align(map_zoom_label, LV_TEXT_ALIGN_CENTER, 0); lv_obj_set_style_pad_top(map_zoom_label, 3, 0);
    map_zoom_out = map_tool_button(map_zoom_controls, LV_SYMBOL_MINUS, lv_pct(100), map_zoom_clicked, (void *)(intptr_t)-1);
    lv_obj_set_style_border_width(map_zoom_out, 0, 0);
    map_attribution = label(map_view, "OpenStreetMap contributors / Natural Earth", MUTED);
    lv_obj_set_style_bg_color(map_attribution, lv_color_hex(PAPER), 0); lv_obj_set_style_bg_opa(map_attribution, LV_OPA_80, 0);
    lv_obj_set_style_text_align(map_attribution, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_ver(map_attribution, 2, 0); lv_obj_align(map_attribution, LV_ALIGN_BOTTOM_MID, 0, 0);
    map_download_panel = panel(map_view); lv_obj_set_floating(map_download_panel, true);
    lv_obj_set_height(map_download_panel, LV_SIZE_CONTENT); lv_obj_set_style_pad_all(map_download_panel, 12, 0);
    lv_obj_set_style_pad_row(map_download_panel, 10, 0); lv_obj_set_scroll_chain(map_download_panel, false);
    lv_obj_set_style_shadow_width(map_download_panel, 12, 0); lv_obj_set_style_shadow_opa(map_download_panel, LV_OPA_20, 0);
    lv_obj_align(map_download_panel, LV_ALIGN_TOP_LEFT, 8, 8);
    lv_obj_t * download_heading = row(map_download_panel);
    lv_obj_t * download_title = label(download_heading, "Offline maps", INK);
    lv_obj_set_width(download_title, 0); lv_obj_set_flex_grow(download_title, 1); lv_obj_set_style_text_font(download_title, &lv_font_montserrat_20, 0);
    map_download_close = map_tool_button(download_heading, LV_SYMBOL_CLOSE, 40, map_download_close_clicked, NULL);
    map_download_scope = dropdown(map_download_panel, "Download range", "Nearby streets (~10 km)\nArea overview (Z10-13)\nArea streets (Z10-15)\nWorld overview (Z2-5)", 3);
    map_download = button(map_download_panel, "Download area", map_download_clicked, NULL);
    lv_obj_set_width(map_download, lv_pct(100)); lv_obj_set_flex_grow(map_download, 0);
    map_download_progress = lv_bar_create(map_download_panel); lv_obj_set_size(map_download_progress, lv_pct(100), 6);
    lv_obj_set_style_bg_color(map_download_progress, lv_color_hex(LINE), LV_PART_MAIN);
    lv_obj_set_style_bg_color(map_download_progress, lv_color_hex(GREEN), LV_PART_INDICATOR);
    map_download_status = label(map_download_panel, "Ready to download over Wi-Fi.", MUTED);
    lv_obj_set_height(map_download_status, 64); lv_label_set_long_mode(map_download_status, LV_LABEL_LONG_DOT);
    label(map_download_panel, "Saved tiles are kept when you stop. Resume to download missing tiles.", MUTED);
    lv_obj_set_hidden(map_download_panel, true);
    map_status = label(pages[2], "Preparing offline map...", MUTED);
    /* Feedback must not resize/rebuild the viewport and erase itself. */
    lv_obj_set_height(map_status, 36); lv_label_set_long_mode(map_status, LV_LABEL_LONG_DOT);
    keyboard = lv_keyboard_create(screen); lv_obj_set_hidden(keyboard, true); lv_obj_add_event_cb(keyboard, keyboard_event, LV_EVENT_ALL, NULL);
    activity_popup = panel(screen); lv_obj_set_floating(activity_popup, true);
    lv_obj_set_height(activity_popup, LV_SIZE_CONTENT); lv_obj_set_style_pad_all(activity_popup, 12, 0);
    lv_obj_set_style_pad_row(activity_popup, 8, 0); lv_obj_set_scroll_chain(activity_popup, false);
    lv_obj_set_style_shadow_width(activity_popup, 16, 0); lv_obj_set_style_shadow_opa(activity_popup, LV_OPA_20, 0);
    lv_obj_t * activity_heading = row(activity_popup);
    lv_obj_t * activity_title = label(activity_heading, "Message count", INK);
    lv_obj_set_width(activity_title, 0); lv_obj_set_flex_grow(activity_title, 1); lv_obj_set_style_text_font(activity_title, &lv_font_montserrat_20, 0);
    activity_close = button(activity_heading, LV_SYMBOL_CLOSE, activity_close_clicked, NULL);
    lv_obj_set_size(activity_close, 40, 40); lv_obj_set_flex_grow(activity_close, 0);
    lv_obj_set_style_bg_color(activity_close, lv_color_hex(SOFT), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(activity_close, 0), lv_color_hex(GREEN), 0);
    device_name_label = label(activity_popup, "Local device", INK); lv_label_set_long_mode(device_name_label, LV_LABEL_LONG_DOT);
    identity = label(activity_popup, "Device ID unavailable", MUTED); lv_label_set_long_mode(identity, LV_LABEL_LONG_DOT);
    lv_obj_t * counters = row(activity_popup);
    lv_obj_t * tx_counter = form_column(counters), * rx_counter = form_column(counters);
    label(tx_counter, "Sent (TX)", MUTED); activity_tx = label(tx_counter, "0", GREEN);
    label(rx_counter, "Received (RX)", MUTED); activity_rx = label(rx_counter, "0", GREEN);
    lv_obj_set_style_text_font(activity_tx, &lv_font_montserrat_20, 0); lv_obj_set_style_text_font(activity_rx, &lv_font_montserrat_20, 0);
    label(activity_popup, "Messages this app session.\nTX = accepted by daemon.", MUTED);
    lv_obj_t * activity_actions = row(activity_popup);
    button(activity_actions, "Device", settings_open_clicked, (void *)(intptr_t)SETTINGS_DEVICE);
    button(activity_actions, "Connection", settings_open_clicked, (void *)(intptr_t)SETTINGS_CONNECTION);
    lv_obj_set_hidden(activity_popup, true);
    /* A full overlay prevents a confirmation tap from activating a control
     * behind it. The panels stay alive so pointer targets are never rebuilt. */
    chat_actions_overlay = lv_obj_create(screen); plain(chat_actions_overlay);
    lv_obj_set_floating(chat_actions_overlay, true); lv_obj_set_size(chat_actions_overlay, lv_pct(100), lv_pct(100));
    lv_obj_align(chat_actions_overlay, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_clickable(chat_actions_overlay, true);
    lv_obj_set_style_bg_color(chat_actions_overlay, lv_color_hex(INK), 0);
    lv_obj_set_style_bg_opa(chat_actions_overlay, LV_OPA_40, 0);
    lv_obj_add_event_cb(chat_actions_overlay, chat_actions_background, LV_EVENT_CLICKED, NULL);
    chat_menu = panel(chat_actions_overlay); lv_obj_set_height(chat_menu, LV_SIZE_CONTENT); lv_obj_center(chat_menu);
    label(chat_menu, "Chat options", INK);
    chat_menu_clear = button(chat_menu, "Clear this chat...", chat_clear_prompt, NULL);
    lv_obj_set_width(chat_menu_clear, lv_pct(100)); lv_obj_set_flex_grow(chat_menu_clear, 0);
    lv_obj_set_style_bg_color(chat_menu_clear, lv_color_hex(SOFT), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(chat_menu_clear, 0), lv_color_hex(RED), 0);
    chat_menu_cancel = button(chat_menu, "Cancel", chat_actions_cancel, NULL);
    lv_obj_set_width(chat_menu_cancel, lv_pct(100)); lv_obj_set_flex_grow(chat_menu_cancel, 0);
    chat_clear_panel = panel(chat_actions_overlay); lv_obj_set_height(chat_clear_panel, LV_SIZE_CONTENT); lv_obj_center(chat_clear_panel);
    chat_clear_title = label(chat_clear_panel, "Clear this chat?", INK);
    chat_clear_target = label(chat_clear_panel, "", GREEN);
    chat_clear_text = label(chat_clear_panel, "", MUTED);
    lv_obj_t * clear_actions = row(chat_clear_panel);
    chat_clear_cancel = button(clear_actions, "Cancel", chat_actions_cancel, NULL);
    chat_clear_confirm = button(clear_actions, "Clear", chat_clear_clicked, NULL);
    lv_obj_set_style_bg_color(chat_clear_confirm, lv_color_hex(RED), 0);
    lv_obj_set_hidden(chat_clear_panel, true); lv_obj_set_hidden(chat_actions_overlay, true);
    clear_chat_confirming = false; clear_chat_result = false;
    lv_obj_add_event_cb(screen, resized, LV_EVENT_SIZE_CHANGED, NULL);
    map_prepare_root();
    update_frequency_label();
    layout();
    /* The radio daemon is on the same board, so connect on application start.
     * Settings > Connection exposes Connect/Disconnect for retry and testing. */
    mesh_backend_start(backend, &config);
    mesh_backend_snapshot(backend, &state); render_conversations(); render_nodes(); render_map(); refresh(NULL); timer = lv_timer_create(refresh, 150, NULL);
}
bool app_ui_exit_requested(void) { return exiting; }
void app_ui_destroy(void) {
    lv_async_call_cancel(map_finish_pinch, NULL);
    map_pinching = false;
    map_save_view();
    if(timer) { lv_timer_delete(timer); timer = NULL; }
    if(map_downloader) { mesh_map_downloader_destroy(map_downloader); map_downloader = NULL; }
    for(lv_indev_t * d = lv_indev_get_next(NULL); d; d = lv_indev_get_next(d)) {
        lv_indev_remove_event_cb_with_user_data(d, activity_pointer_event, NULL);
        lv_indev_remove_event_cb_with_user_data(d, external_keyboard_event, NULL);
    }
    lv_obj_remove_event_cb(screen, resized); lv_group_set_default(NULL); lv_obj_clean(screen); lv_group_delete(group);
    chat_home = conversation_list = chat_thread = chat_title = chat_avatar = map_download_scope = NULL;
    chat_options = chat_actions_overlay = chat_menu = chat_menu_clear = chat_menu_cancel = NULL;
    chat_clear_panel = chat_clear_title = chat_clear_target = chat_clear_text = chat_clear_confirm = chat_clear_cancel = NULL;
    clear_chat_confirming = false; clear_chat_result = false;
    chat_list_page = chat_list_title = contact_search = NULL;
    node_list_page = node_heading = node_detail_page = node_detail_body = node_detail_title = node_detail_avatar = node_detail_hint = node_message_button = NULL;
    settings_home = settings_content = settings_title = settings_back = settings_footer = connect_button = NULL;
    device_name_label = device_avatar = connection_identity = NULL;
    header_title = header_activity = header_device = header_link = header_link_symbol = header_tx = header_rx = NULL;
    map_view = map_zoom_controls = map_attribution = map_download_panel = map_download_toggle = map_download_close = map_download_progress = NULL;
    activity_popup = activity_close = activity_tx = activity_rx = NULL;
    memset(header_link_lines, 0, sizeof(header_link_lines));
    memset(settings_sections, 0, sizeof(settings_sections)); memset(settings_entries, 0, sizeof(settings_entries));
    memset(settings_summaries, 0, sizeof(settings_summaries)); memset(settings_rows, 0, sizeof(settings_rows));
    memset(node_values, 0, sizeof(node_values));
    memset(node_section_bodies, 0, sizeof(node_section_bodies)); memset(node_section_buttons, 0, sizeof(node_section_buttons));
    memset(node_section_arrows, 0, sizeof(node_section_arrows)); memset(node_section_hints, 0, sizeof(node_section_hints));
    memset(chat_category_buttons, 0, sizeof(chat_category_buttons)); memset(chat_category_counts, 0, sizeof(chat_category_counts)); memset(chat_category_badges, 0, sizeof(chat_category_badges));
    body = keyboard = map_surface = map_status = map_zoom_label = map_zoom_out = map_zoom_in = map_fit = map_download = map_download_status = NULL; group = NULL; active_chat = -1; chat_count = 0; map_tile_count = 0; map_center_valid = false; map_recenter_requested = false; map_download_was_active = false; auto_connect = false; reconnect_ticks = 0;
}
