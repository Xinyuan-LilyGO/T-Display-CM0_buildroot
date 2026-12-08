#include "app_ui.h"
#include "usb_speed.h"
#include "usb_link.h"

#include <stdio.h>
#include <string.h>
#include <lvgl/lvgl.h>

#define BACKGROUND 0xF2F5FA
#define SURFACE    0xFFFFFF
#define INK        0x14243B
#define MUTED      0x63738A
#define BORDER     0xDFE6F0
#define BLUE       0x2563EB
#define GREEN      0x16845E
#define DEVICE_REFRESH_MS 2000

static lv_obj_t * screen, * body, * device_panel, * result_panel;
static lv_obj_t * device_dropdown, * size_dropdown, * device_info, * refresh_button;
static lv_obj_t * start_button, * stop_button, * write_value, * read_value;
static lv_obj_t * status_label, * progress_label, * progress_bar, * method_label;
static lv_obj_t * result_caption;
static lv_timer_t * poll_timer;
static usb_speed_device_t devices[USB_SPEED_MAX_DEVICES];
static uint32_t last_device_refresh;
static int device_count;
static char scan_error[256];
static usb_speed_status_t status;
static bool stop_pending;
static const uint32_t sizes_mib[] = {64, 256, 512, 1024};

static void refresh_view(void);

static lv_obj_t * label(lv_obj_t * parent, const char * text, uint32_t color, bool large)
{
    lv_obj_t * object = lv_label_create(parent);
    lv_label_set_text(object, text);
    lv_obj_set_width(object, lv_pct(100));
    lv_label_set_long_mode(object, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
    if(large) lv_obj_set_style_text_font(object, &lv_font_montserrat_20, 0);
    return object;
}

static lv_obj_t * container(lv_obj_t * parent, bool card)
{
    lv_obj_t * object = lv_obj_create(parent);
    lv_obj_set_size(object, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(object, lv_color_hex(SURFACE), 0);
    lv_obj_set_style_bg_opa(object, card ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(object, card ? 1 : 0, 0);
    lv_obj_set_style_border_color(object, lv_color_hex(BORDER), 0);
    lv_obj_set_style_radius(object, card ? 14 : 0, 0);
    lv_obj_set_style_pad_all(object, card ? 20 : 0, 0);
    lv_obj_set_style_pad_row(object, 16, 0);
    lv_obj_set_style_pad_column(object, 14, 0);
    lv_obj_set_flex_flow(object, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(object, false);
    return object;
}

static lv_obj_t * button(lv_obj_t * parent, const char * text, uint32_t color, lv_event_cb_t callback)
{
    lv_obj_t * object = lv_button_create(parent);
    lv_obj_set_size(object, lv_pct(100), 50);
    lv_obj_set_style_radius(object, 10, 0);
    lv_obj_set_style_pad_all(object, 8, 0);
    lv_obj_set_style_shadow_width(object, 0, 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_outline_color(object, lv_color_hex(BLUE), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_width(object, 2, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(object, callback, LV_EVENT_CLICKED, NULL);
    lv_obj_t * caption = lv_label_create(object);
    lv_obj_set_width(caption, lv_pct(100));
    lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(caption, text);
    lv_obj_set_style_text_color(caption, lv_color_white(), 0);
    lv_obj_center(caption);
    return object;
}

static void set_enabled(lv_obj_t * object, bool enabled)
{
    if(enabled) lv_obj_remove_state(object, LV_STATE_DISABLED);
    else lv_obj_add_state(object, LV_STATE_DISABLED);
}

static int selected_device(void)
{
    int index = (int)lv_dropdown_get_selected(device_dropdown);
    return index < device_count ? index : -1;
}

static uint64_t selected_size(void)
{
    uint32_t index = lv_dropdown_get_selected(size_dropdown);
    if(index >= sizeof(sizes_mib) / sizeof(sizes_mib[0])) index = 0;
    return sizes_mib[index] * USB_SPEED_MIB;
}

static bool ready_to_start(char * reason, size_t size)
{
    int index = selected_device();
    if(scan_error[0]) snprintf(reason, size, "%s", scan_error);
    else if(index < 0) snprintf(reason, size, "Waiting for system-mounted USB storage.");
    else if(!devices[index].mount_id) snprintf(reason, size, "USB mount changed. Waiting for the device list to update.");
    else if(devices[index].read_only) snprintf(reason, size, "USB drive is read-only. Choose writable storage.");
    else if(devices[index].free_bytes < selected_size() + 16 * USB_SPEED_MIB) {
        /* Round free space down so a drive just below the threshold cannot
         * appear to have enough space for an integer-MiB test. */
        snprintf(reason, size, "Not enough space: %llu MiB free; %llu MiB required (%llu + 16 reserve).",
                 (unsigned long long)(devices[index].free_bytes / USB_SPEED_MIB),
                 (unsigned long long)(selected_size() / USB_SPEED_MIB + 16),
                 (unsigned long long)(selected_size() / USB_SPEED_MIB));
    }
    else {
        snprintf(reason, size, "Ready to test.");
        return true;
    }
    return false;
}

static void show_device(void)
{
    int index = selected_device();
    if(index < 0) {
        lv_label_set_text(device_info, "Wait for the system to mount your USB drive. It will appear automatically.");
        return;
    }
    const usb_speed_device_t * device = &devices[index];
    char text[USB_SPEED_PATH_MAX + 400], link[96], space[64];
    if(device->free_bytes < 1024 * USB_SPEED_MIB)
        snprintf(space, sizeof(space), "%llu MiB free",
                 (unsigned long long)(device->free_bytes / USB_SPEED_MIB));
    else
        snprintf(space, sizeof(space), "%.2f GiB free", (double)device->free_bytes / (1024 * USB_SPEED_MIB));
    usb_link_format(device->link_kbps, link, sizeof(link));
    const char * warning = device->link_kbps > 0 && device->link_kbps < 480000 ?
                          "\nBelow 480 Mbps: check USB connection." : "";
    snprintf(text, sizeof(text), "%s\n%s  /  %s\n%s%s%s", device->mount_path,
             device->filesystem, space,
             link, warning,
             device->read_only ? "\nRead-only device" : "");
    lv_label_set_text(device_info, text);
}

static bool same_mount(const usb_speed_device_t * a, const usb_speed_device_t * b)
{
    return a->mount_id == b->mount_id && a->major_id == b->major_id && a->minor_id == b->minor_id &&
           !strcmp(a->source, b->source) && !strcmp(a->mount_path, b->mount_path);
}

static void refresh_devices(bool preserve_result)
{
    /* Keep this scan buffer off the UI thread's stack. */
    static usb_speed_device_t scanned[USB_SPEED_MAX_DEVICES];
    int old = selected_device();
    scan_error[0] = '\0';
    int count = usb_speed_scan(scanned, USB_SPEED_MAX_DEVICES, scan_error, sizeof(scan_error));
    if(count < 0) count = 0;
    bool list_changed = count != device_count, selection_kept = false;
    uint32_t selection = 0;
    for(int i = 0; i < count; ++i) {
        if(old >= 0 && same_mount(&devices[old], &scanned[i])) {
            selection = (uint32_t)i;
            selection_kept = true;
        }
        if(i >= device_count || !same_mount(&devices[i], &scanned[i]) ||
           strcmp(devices[i].filesystem, scanned[i].filesystem) ||
           devices[i].read_only != scanned[i].read_only) list_changed = true;
    }
    if(!preserve_result && old >= 0 && !selection_kept) {
        memset(&status, 0, sizeof(status));
        lv_label_set_text(result_caption, "TRANSFER SPEED");
    }
    device_count = count;
    memcpy(devices, scanned, (size_t)count * sizeof(devices[0]));
    if(list_changed) {
        lv_dropdown_clear_options(device_dropdown);
        for(int i = 0; i < device_count; ++i) {
            char option[256];
            const char * name = strrchr(devices[i].source, '/');
            name = name ? name + 1 : devices[i].source;
            snprintf(option, sizeof(option), "%.90s  (%s)%s", name, devices[i].filesystem,
                     devices[i].read_only ? " [RO]" : "");
            /* A mount/source name must not create extra dropdown entries. */
            for(char * p = option; *p; ++p) if(*p == '\n' || *p == '\r') *p = ' ';
            lv_dropdown_add_option(device_dropdown, option, LV_DROPDOWN_POS_LAST);
        }
        if(!device_count) lv_dropdown_set_options(device_dropdown, "No mounted USB drive");
        lv_dropdown_set_selected(device_dropdown, selection);
    }
    show_device();
    refresh_view();
    last_device_refresh = lv_tick_get();
}

static void refresh_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    if(!status.running) {
        memset(&status, 0, sizeof(status));
        lv_label_set_text(result_caption, "TRANSFER SPEED");
        refresh_devices(false);
    }
}

static void selection_changed(lv_event_t * event)
{
    LV_UNUSED(event);
    if(status.running) return;
    /* Results belong to the old selection; clear them when the user changes it. */
    memset(&status, 0, sizeof(status));
    lv_label_set_text(result_caption, "TRANSFER SPEED");
    show_device();
    refresh_view();
}

static void start_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    int index = selected_device();
    if(status.running || index < 0) return;
    char error[256];
    if(!ready_to_start(error, sizeof(error))) {
        lv_label_set_text(status_label, error);
        return;
    }
    if(!usb_speed_start(&devices[index], selected_size(), error, sizeof(error))) {
        lv_label_set_text(status_label, error);
        return;
    }
    char caption[160];
    const char * source = strrchr(devices[index].source, '/');
    snprintf(caption, sizeof(caption), "TRANSFER SPEED / %.90s", source ? source + 1 : devices[index].source);
    lv_label_set_text(result_caption, caption);
    stop_pending = false;
    usb_speed_poll(&status);
    lv_label_set_text(status_label, status.message);
    refresh_view();
}

static void stop_clicked(lv_event_t * event)
{
    LV_UNUSED(event);
    if(!status.running || stop_pending) return;
    usb_speed_cancel();
    stop_pending = true;
    lv_label_set_text(status_label, "Stopping after the current USB operation...");
    refresh_view();
}

static void refresh_view(void)
{
    int index = selected_device();
    char reason[256];
    bool writable = ready_to_start(reason, sizeof(reason));
    set_enabled(start_button, !status.running && writable);
    set_enabled(stop_button, status.running && !stop_pending);
    set_enabled(refresh_button, !status.running);
    set_enabled(device_dropdown, !status.running && device_count > 0);
    set_enabled(size_dropdown, !status.running);
    if(status.phase == USB_SPEED_IDLE) lv_label_set_text(status_label, reason);

    char text[128];
    if(status.write_bytes) {
        snprintf(text, sizeof(text), "%.2f%s", status.write_mib_s,
                 status.write_complete ? "" : " *");
        lv_label_set_text(write_value, text);
    }
    else lv_label_set_text(write_value, "--");
    if(status.read_bytes) {
        snprintf(text, sizeof(text), "%.2f%s", status.read_mib_s,
                 status.read_complete ? "" : " *");
        lv_label_set_text(read_value, text);
    }
    else lv_label_set_text(read_value, "--");
    int progress = status.total_bytes ?
        (int)((status.write_bytes + status.read_bytes) * 100 / (2 * status.total_bytes)) : 0;
    lv_bar_set_value(progress_bar, progress, LV_ANIM_OFF);
    snprintf(text, sizeof(text), "%d%%  /  %.0f of %.0f MiB  /  %.1f s", progress,
             (double)(status.write_bytes + status.read_bytes) / USB_SPEED_MIB,
             (double)(2 * status.total_bytes) / USB_SPEED_MIB, status.elapsed_seconds);
    lv_label_set_text(progress_label, text);
    const char * blocked_hint = status.phase == USB_SPEED_IDLE ?
                               "Choose writable storage with enough free space. Availability updates automatically." : reason;
    lv_label_set_text(method_label, !status.running && index >= 0 && !writable ? blocked_hint :
                      "Sequential write + read. Write includes flushing to storage. "
                      "Read bypasses the system cache. * = unfinished result.");
}

static void poll_status(lv_timer_t * timer)
{
    LV_UNUSED(timer);
    /* Do not resurrect a previous result after the user changes the selection. */
    if(!status.running) {
        if(lv_tick_elaps(last_device_refresh) >= DEVICE_REFRESH_MS &&
           !lv_dropdown_is_open(device_dropdown) && !lv_dropdown_is_open(size_dropdown))
            refresh_devices(false);
        return;
    }
    usb_speed_poll(&status);
    /* Preserve completion or I/O errors even if the tested drive vanished. */
    if(!status.running) refresh_devices(true);
    if(!stop_pending || !status.running) lv_label_set_text(status_label, status.message);
    refresh_view();
}

static void update_layout(void)
{
    int32_t width = lv_obj_get_width(screen), height = lv_obj_get_height(screen);
    bool wide = width >= 760 && width > height;
    lv_obj_set_flex_flow(body, wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(body, width < 400 ? 12 : 20, 0);
    lv_obj_set_width(device_panel, wide ? lv_pct(42) : lv_pct(100));
    lv_obj_set_width(result_panel, wide ? 0 : lv_pct(100));
    lv_obj_set_flex_grow(result_panel, wide ? 1 : 0);
}

static void resized(lv_event_t * event)
{
    if(lv_event_get_target_obj(event) == screen) update_layout();
}

void app_ui_create(void)
{
    memset(&status, 0, sizeof(status));
    device_count = 0;
    stop_pending = false;
    screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(BACKGROUND), 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(screen, false);

    lv_obj_t * header = container(screen, false);
    lv_obj_set_style_pad_all(header, 20, 0);
    lv_obj_set_style_pad_row(header, 6, 0);
    label(header, LV_SYMBOL_USB "  USB Speed", INK, true);
    label(header, "Measure your USB storage", MUTED, false);

    body = container(screen, false);
    lv_obj_set_height(body, 0);
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_scrollable(body, true);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    device_panel = container(body, true);
    label(device_panel, "USB STORAGE", MUTED, false);
    device_dropdown = lv_dropdown_create(device_panel);
    lv_obj_set_width(device_dropdown, lv_pct(100));
    lv_dropdown_set_options(device_dropdown, "No mounted USB drive");
    lv_obj_add_event_cb(device_dropdown, selection_changed, LV_EVENT_VALUE_CHANGED, NULL);
    device_info = label(device_panel, "", MUTED, false);
    refresh_button = button(device_panel, LV_SYMBOL_REFRESH "  Refresh devices", MUTED, refresh_clicked);
    label(device_panel, "TEST FILE SIZE", MUTED, false);
    size_dropdown = lv_dropdown_create(device_panel);
    lv_obj_set_width(size_dropdown, lv_pct(100));
    lv_dropdown_set_options(size_dropdown, "64 MiB\n256 MiB\n512 MiB\n1024 MiB");
    lv_dropdown_set_selected(size_dropdown, 0);
    lv_obj_add_event_cb(size_dropdown, selection_changed, LV_EVENT_VALUE_CHANGED, NULL);
    label(device_panel, "Uses a temporary file. Your existing files are kept.", MUTED, false);
    lv_obj_t * actions = container(device_panel, false);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
    start_button = button(actions, LV_SYMBOL_PLAY "  Start test", BLUE, start_clicked);
    stop_button = button(actions, LV_SYMBOL_STOP "  Stop", MUTED, stop_clicked);
    lv_obj_set_width(start_button, 0);
    lv_obj_set_width(stop_button, 0);
    lv_obj_set_flex_grow(start_button, 1);
    lv_obj_set_flex_grow(stop_button, 1);

    result_panel = container(body, true);
    result_caption = label(result_panel, "TRANSFER SPEED", MUTED, false);
    lv_obj_t * speeds = container(result_panel, false);
    lv_obj_set_flex_flow(speeds, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(speeds, 10, 0);
    lv_obj_t * write_card = container(speeds, true);
    lv_obj_set_width(write_card, 0);
    lv_obj_set_flex_grow(write_card, 1);
    lv_obj_set_style_pad_all(write_card, 10, 0);
    lv_obj_set_style_pad_row(write_card, 6, 0);
    lv_obj_set_style_bg_color(write_card, lv_color_hex(0xEFF5FF), 0);
    label(write_card, LV_SYMBOL_DOWNLOAD "  WRITE", BLUE, false);
    write_value = label(write_card, "--", INK, true);
    label(write_card, "MiB/s", MUTED, false);
    lv_obj_t * read_card = container(speeds, true);
    lv_obj_set_width(read_card, 0);
    lv_obj_set_flex_grow(read_card, 1);
    lv_obj_set_style_pad_all(read_card, 10, 0);
    lv_obj_set_style_pad_row(read_card, 6, 0);
    lv_obj_set_style_bg_color(read_card, lv_color_hex(0xEDF9F3), 0);
    label(read_card, LV_SYMBOL_UPLOAD "  READ", GREEN, false);
    read_value = label(read_card, "--", INK, true);
    label(read_card, "MiB/s", MUTED, false);
    status_label = label(result_panel, "Waiting for system-mounted USB storage.", INK, false);
    progress_bar = lv_bar_create(result_panel);
    lv_obj_set_size(progress_bar, lv_pct(100), 10);
    lv_obj_set_style_bg_color(progress_bar, lv_color_hex(BLUE), LV_PART_INDICATOR);
    progress_label = label(result_panel, "", MUTED, false);
    method_label = label(result_panel, "", MUTED, false);
    update_layout();
    refresh_devices(false);
    lv_obj_add_event_cb(screen, resized, LV_EVENT_SIZE_CHANGED, NULL);
    poll_timer = lv_timer_create(poll_status, 100, NULL);
}

void app_ui_destroy(void)
{
    if(poll_timer) { lv_timer_delete(poll_timer); poll_timer = NULL; }
    if(screen) lv_obj_remove_event_cb(screen, resized);
    usb_speed_shutdown();
}
