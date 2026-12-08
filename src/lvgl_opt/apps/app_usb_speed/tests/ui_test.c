#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/app_ui.c"

static int mock_count, start_count, cancel_count, scan_count;
static uint32_t mock_link_kbps = 480000;
static uint64_t mock_free_bytes = 16 * 1024 * USB_SPEED_MIB;
static bool mock_read_only, mock_scan_failure, mock_reverse_order;
static unsigned long mock_mount_generation;
static usb_speed_status_t mock_status;
static uint64_t requested_size;
static char requested_source[USB_SPEED_PATH_MAX];
static unsigned char frame[1232 * 1232 * 3], draw_buffer[1232 * 60 * 3];

int usb_speed_scan(usb_speed_device_t * out, size_t capacity, char * error, size_t size)
{
    ++scan_count;
    if(size) error[0] = 0;
    if(mock_scan_failure) {
        snprintf(error, size, "Read mounted devices: Permission denied");
        return -1;
    }
    assert((size_t)mock_count <= capacity);
    for(int i = 0; i < mock_count; ++i) {
        int device = mock_reverse_order ? mock_count - i - 1 : i;
        memset(&out[i], 0, sizeof(out[i]));
        snprintf(out[i].mount_path, sizeof(out[i].mount_path), "/media/USB Drive %d", device + 1);
        snprintf(out[i].source, sizeof(out[i].source), "/dev/sd%c1", 'a' + device);
        strcpy(out[i].filesystem, "exfat");
        out[i].free_bytes = mock_free_bytes;
        out[i].read_only = mock_read_only;
        out[i].mount_id = 123 + (unsigned long)device + mock_mount_generation;
        out[i].link_kbps = mock_link_kbps;
    }
    return mock_count;
}

bool usb_speed_start(const usb_speed_device_t * device, uint64_t bytes, char * error, size_t size)
{
    (void)error; (void)size;
    snprintf(requested_source, sizeof(requested_source), "%s", device->source);
    ++start_count;
    requested_size = bytes;
    memset(&mock_status, 0, sizeof(mock_status));
    mock_status.running = true;
    mock_status.phase = USB_SPEED_PREPARING;
    mock_status.total_bytes = bytes;
    strcpy(mock_status.message, "Checking USB storage...");
    return true;
}

void usb_speed_poll(usb_speed_status_t * out) { *out = mock_status; }
void usb_speed_cancel(void) { ++cancel_count; }
void usb_speed_shutdown(void) { }

static void flush(lv_display_t * display, const lv_area_t * area, uint8_t * pixels)
{
    int width = lv_display_get_horizontal_resolution(display);
    int part = area->x2 - area->x1 + 1;
    for(int y = area->y1; y <= area->y2; ++y)
        memcpy(frame + (y * width + area->x1) * 3,
               pixels + (y - area->y1) * part * 3, (size_t)part * 3);
    lv_display_flush_ready(display);
}

static void render(void)
{
    lv_obj_update_layout(screen);
    for(int i = 0; i < 4; ++i) { lv_tick_inc(40); lv_timer_handler(); }
}

static void capture(const char * path, lv_display_t * display)
{
    FILE * file = fopen(path, "wb");
    assert(file);
    int width = lv_display_get_horizontal_resolution(display);
    int height = lv_display_get_vertical_resolution(display);
    fprintf(file, "P6\n%d %d\n255\n", width, height);
    for(int i = 0; i < width * height; ++i) {
        fputc(frame[3 * i + 2], file); fputc(frame[3 * i + 1], file); fputc(frame[3 * i], file);
    }
    fclose(file);
}

static void check_widths(lv_obj_t * parent)
{
    for(uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
        lv_obj_t * child = lv_obj_get_child(parent, (int32_t)i);
        assert(lv_obj_get_width(child) <= lv_obj_get_width(parent));
        check_widths(child);
    }
}

int main(void)
{
    lv_init();
    lv_display_t * display = lv_display_create(568, 1232);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB888);
    lv_display_set_buffers(display, draw_buffer, NULL, sizeof(draw_buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    app_ui_create();
    render();
    assert(lv_obj_has_state(start_button, LV_STATE_DISABLED));
    mock_count = 1;
    lv_tick_inc(2000);
    render();
    assert(device_count == 1);
    assert(!lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(strstr(lv_label_get_text(device_info), "480 Mbps"));
    lv_obj_send_event(start_button, LV_EVENT_CLICKED, NULL);
    assert(start_count == 1 && requested_size == 64 * USB_SPEED_MIB);
    assert(!strcmp(requested_source, "/dev/sda1"));
    assert(lv_obj_has_state(device_dropdown, LV_STATE_DISABLED));
    lv_obj_send_event(start_button, LV_EVENT_CLICKED, NULL);
    assert(start_count == 1);
    mock_status.phase = USB_SPEED_READING;
    mock_status.write_bytes = mock_status.total_bytes;
    mock_status.write_complete = true;
    mock_status.write_mib_s = 32.75;
    mock_status.read_bytes = mock_status.total_bytes / 2;
    mock_status.read_mib_s = 88.50;
    mock_status.elapsed_seconds = 10.2;
    strcpy(mock_status.message, "Reading with system cache bypassed...");
    render();
    assert(lv_bar_get_value(progress_bar) == 75);
    /* Device scans pause during I/O, even if a drive disappears. */
    int scans_before = scan_count;
    mock_count = 0;
    lv_tick_inc(2000);
    render();
    assert(scan_count == scans_before && device_count == 1 && status.running);
    mock_count = 1;
    check_widths(screen);
    capture("usb-speed-portrait.ppm", display);
    const int dimensions[][2] = {{1232, 568}, {320, 480}, {800, 480}, {568, 1232}};
    for(size_t i = 0; i < sizeof(dimensions) / sizeof(dimensions[0]); ++i) {
        lv_display_set_resolution(display, dimensions[i][0], dimensions[i][1]);
        render();
        check_widths(screen);
        assert(status.running && lv_bar_get_value(progress_bar) == 75);
        assert(strstr(lv_label_get_text(write_value), "32.75"));
        if(i == 0) {
            lv_area_t bounds;
            lv_obj_get_coords(stop_button, &bounds);
            assert(bounds.y2 < dimensions[i][1]);
            capture("usb-speed-landscape.ppm", display);
        }
    }
    lv_obj_send_event(stop_button, LV_EVENT_CLICKED, NULL);
    assert(cancel_count == 1 && lv_obj_has_state(stop_button, LV_STATE_DISABLED));
    mock_status.running = false;
    mock_status.phase = USB_SPEED_CANCELLED;
    strcpy(mock_status.message, "Test stopped. Temporary file removed.");
    render();
    assert(!lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(strstr(lv_label_get_text(status_label), "stopped"));
    lv_obj_send_event(refresh_button, LV_EVENT_CLICKED, NULL);
    render();
    assert(!strcmp(lv_label_get_text(write_value), "--"));
    lv_dropdown_set_selected(size_dropdown, 0);
    lv_obj_send_event(size_dropdown, LV_EVENT_VALUE_CHANGED, NULL);
    render();
    assert(!strcmp(lv_label_get_text(write_value), "--"));
    lv_obj_send_event(start_button, LV_EVENT_CLICKED, NULL);
    assert(requested_size == 64 * USB_SPEED_MIB);
    mock_status.running = false;
    mock_status.phase = USB_SPEED_ERROR;
    strcpy(mock_status.message, "Write USB: Input/output error");
    render();
    assert(strstr(lv_label_get_text(status_label), "Input/output error"));
    devices[0].read_only = true;
    refresh_view();
    assert(lv_obj_has_state(start_button, LV_STATE_DISABLED));
    devices[0].read_only = false;
    devices[0].free_bytes = USB_SPEED_MIB;
    refresh_view();
    assert(lv_obj_has_state(start_button, LV_STATE_DISABLED));

    /* System mount disappearance removes the device and prevents starting. */
    mock_count = 0;
    lv_obj_send_event(refresh_button, LV_EVENT_CLICKED, NULL);
    render();
    assert(lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(lv_obj_has_state(device_dropdown, LV_STATE_DISABLED));
    assert(strstr(lv_dropdown_get_options(device_dropdown), "No mounted USB drive"));
    assert(strstr(lv_label_get_text(device_info), "system to mount"));
    lv_obj_send_event(start_button, LV_EVENT_CLICKED, NULL);
    assert(start_count == 2);
    capture("usb-speed-waiting.ppm", display);

    /* A device mounted by the system appears after refresh, with link info. */
    mock_count = 1;
    mock_link_kbps = 12000;
    lv_obj_send_event(refresh_button, LV_EVENT_CLICKED, NULL);
    render();
    assert(strstr(lv_label_get_text(device_info), "16.00 GiB free"));
    assert(strstr(lv_label_get_text(device_info), "Full-Speed / 12 Mbps"));
    assert(strstr(lv_label_get_text(device_info), "check USB connection"));
    assert(!lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(strstr(lv_label_get_text(lv_obj_get_child(start_button, 0)), "Start test"));
    lv_display_set_resolution(display, 320, 480);
    render();
    check_widths(screen);
    lv_obj_send_event(start_button, LV_EVENT_CLICKED, NULL);
    assert(start_count == 3 && status.phase == USB_SPEED_PREPARING);
    mock_status.running = false;
    mock_status.phase = USB_SPEED_DONE;
    mock_status.write_bytes = mock_status.read_bytes = requested_size;
    mock_status.write_complete = mock_status.read_complete = true;
    mock_status.write_mib_s = 32.75;
    mock_status.read_mib_s = 88.50;
    strcpy(mock_status.message, "Test complete. Temporary file removed.");
    render();
    assert(devices[0].mount_id == 123);
    assert(strstr(lv_label_get_text(lv_obj_get_child(start_button, 0)), "Start test"));
    assert(strstr(lv_label_get_text(write_value), "32.75"));
    assert(lv_bar_get_value(progress_bar) == 100);
    mock_link_kbps = 0;
    lv_obj_send_event(refresh_button, LV_EVENT_CLICKED, NULL);
    render();
    assert(strstr(lv_label_get_text(device_info), "link speed unavailable"));
    assert(!strstr(lv_label_get_text(device_info), "check USB connection"));
    assert(!lv_obj_has_state(start_button, LV_STATE_DISABLED));
    /* Refresh preserves the selected partition, and Start targets that drive. */
    mock_count = 2;
    lv_obj_send_event(refresh_button, LV_EVENT_CLICKED, NULL);
    lv_dropdown_set_selected(device_dropdown, 1);
    lv_obj_send_event(device_dropdown, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_send_event(refresh_button, LV_EVENT_CLICKED, NULL);
    assert(lv_dropdown_get_selected(device_dropdown) == 1);
    assert(strstr(lv_label_get_text(device_info), "USB Drive 2"));
    lv_obj_send_event(start_button, LV_EVENT_CLICKED, NULL);
    assert(!strcmp(requested_source, "/dev/sdb1"));
    assert(strstr(lv_label_get_text(result_caption), "sdb1"));
    mock_status.running = false;
    mock_status.phase = USB_SPEED_DONE;
    render();

    /* 79 MiB used to round to 0.08 GiB while Start was disabled and Ready
     * was shown. The requirement is 64 MiB plus the 16 MiB reserve. */
    mock_free_bytes = 79 * USB_SPEED_MIB;
    lv_obj_send_event(refresh_button, LV_EVENT_CLICKED, NULL);
    render();
    assert(lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(strstr(lv_label_get_text(device_info), "79 MiB free"));
    assert(strstr(lv_label_get_text(status_label), "Not enough space"));
    assert(strstr(lv_label_get_text(status_label), "80 MiB required (64 + 16 reserve)"));
    check_widths(screen);
    lv_display_set_resolution(display, 568, 1232);
    render();
    capture("usb-speed-low-space.ppm", display);
    int previous_starts = start_count;
    lv_obj_send_event(start_button, LV_EVENT_CLICKED, NULL);
    assert(start_count == previous_starts);

    mock_free_bytes = 80 * USB_SPEED_MIB - 1;
    lv_obj_send_event(refresh_button, LV_EVENT_CLICKED, NULL);
    assert(lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(strstr(lv_label_get_text(device_info), "79 MiB free"));
    mock_free_bytes++;
    lv_obj_send_event(refresh_button, LV_EVENT_CLICKED, NULL);
    assert(!lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(!strcmp(lv_label_get_text(status_label), "Ready to test."));
    lv_dropdown_set_selected(size_dropdown, 1);
    lv_obj_send_event(size_dropdown, LV_EVENT_VALUE_CHANGED, NULL);
    assert(lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(strstr(lv_label_get_text(status_label), "272 MiB required (256 + 16 reserve)"));
    lv_dropdown_set_selected(size_dropdown, 0);
    lv_obj_send_event(size_dropdown, LV_EVENT_VALUE_CHANGED, NULL);
    assert(!lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(!strcmp(lv_label_get_text(status_label), "Ready to test."));

    mock_read_only = true;
    lv_obj_send_event(refresh_button, LV_EVENT_CLICKED, NULL);
    assert(lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(strstr(lv_label_get_text(status_label), "read-only"));
    mock_scan_failure = true;
    lv_obj_send_event(refresh_button, LV_EVENT_CLICKED, NULL);
    assert(strstr(lv_label_get_text(status_label), "Permission denied"));
    lv_obj_send_event(size_dropdown, LV_EVENT_VALUE_CHANGED, NULL);
    assert(strstr(lv_label_get_text(status_label), "Permission denied"));

    /* Recover from scan errors and update space without a manual refresh. */
    mock_scan_failure = false;
    mock_read_only = false;
    mock_free_bytes = 1024 * USB_SPEED_MIB;
    lv_tick_inc(2000);
    render();
    assert(device_count == 2 && !lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(!strcmp(lv_label_get_text(status_label), "Ready to test."));
    lv_dropdown_set_selected(device_dropdown, 1);
    lv_obj_send_event(device_dropdown, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_send_event(start_button, LV_EVENT_CLICKED, NULL);
    assert(!strcmp(requested_source, "/dev/sdb1"));
    mock_status.running = false;
    mock_status.phase = USB_SPEED_DONE;
    mock_status.write_bytes = mock_status.read_bytes = requested_size;
    mock_status.write_complete = mock_status.read_complete = true;
    mock_status.write_mib_s = 7.22;
    mock_status.read_mib_s = 18.05;
    strcpy(mock_status.message, "Test complete. Temporary file removed.");
    render();
    mock_free_bytes = 79 * USB_SPEED_MIB;
    lv_tick_inc(2000);
    render();
    assert(lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(strstr(lv_label_get_text(device_info), "79 MiB free"));
    assert(strstr(lv_label_get_text(write_value), "7.22"));
    assert(strstr(lv_label_get_text(read_value), "18.05"));
    assert(strstr(lv_label_get_text(status_label), "Test complete"));

    /* An open dropdown is not interrupted; reordering retains the selection. */
    scans_before = scan_count;
    lv_dropdown_open(device_dropdown);
    mock_reverse_order = true;
    mock_free_bytes = 1024 * USB_SPEED_MIB;
    lv_tick_inc(2000);
    render();
    assert(lv_dropdown_is_open(device_dropdown) && scan_count == scans_before);
    lv_dropdown_close(device_dropdown);
    render();
    assert(scan_count > scans_before && lv_dropdown_get_selected(device_dropdown) == 0);
    assert(!strcmp(devices[selected_device()].source, "/dev/sdb1"));
    assert(strstr(lv_label_get_text(result_caption), "sdb1"));
    assert(strstr(lv_label_get_text(write_value), "7.22"));
    assert(!lv_obj_has_state(start_button, LV_STATE_DISABLED));
    scans_before = scan_count;
    lv_dropdown_open(size_dropdown);
    lv_tick_inc(2000);
    render();
    assert(lv_dropdown_is_open(size_dropdown) && scan_count == scans_before);
    lv_dropdown_close(size_dropdown);
    render();
    assert(scan_count > scans_before);

    /* A remount at the same path is a new selection; old speeds are cleared. */
    mock_mount_generation = 100;
    lv_tick_inc(2000);
    render();
    assert(status.phase == USB_SPEED_IDLE);
    assert(!strcmp(lv_label_get_text(write_value), "--"));
    assert(!strcmp(lv_label_get_text(result_caption), "TRANSFER SPEED"));
    mock_count = 0;
    lv_tick_inc(2000);
    render();
    assert(device_count == 0 && lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(strstr(lv_label_get_text(device_info), "appear automatically"));
    mock_count = 1;
    lv_tick_inc(2000);
    render();
    assert(device_count == 1 && !lv_obj_has_state(start_button, LV_STATE_DISABLED));
    assert(!strcmp(lv_label_get_text(status_label), "Ready to test."));
    app_ui_destroy();
    lv_deinit();
    puts("USB layout, resize, actions and failure states passed.");
    return 0;
}
