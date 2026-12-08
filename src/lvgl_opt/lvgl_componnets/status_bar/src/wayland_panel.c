#include "wayland_panel.h"

#include "weston-desktop-shell-client-protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

#define PANEL_BUFFER_COUNT 2
#define PANEL_FLUSH_WAIT_TIMEOUT_MS 50

typedef struct {
    struct wl_buffer * wl_buffer;
    uint8_t * pixels;
    bool busy;
} panel_buffer_t;

typedef struct panel_buffer_set {
    panel_buffer_t buffers[PANEL_BUFFER_COUNT];
    void * mapping;
    size_t mapping_size;
    uint32_t buffer_size;
    uint32_t width;
    uint32_t height;
    struct panel_buffer_set * next;
} panel_buffer_set_t;

struct wayland_panel {
    struct wl_display * wl_display;
    struct wl_registry * registry;
    struct wl_compositor * compositor;
    struct wl_shm * shm;
    struct wl_output * output;
    struct weston_desktop_shell * desktop_shell;
    struct wl_surface * background_surface;
    struct wl_surface * surface;
    struct wl_surface * grab_surface;
    struct wl_callback * frame_callback;
    lv_display_t * lv_display;
    panel_buffer_set_t * buffers;
    panel_buffer_set_t * background_buffers;
    panel_buffer_set_t * retired_buffers;
    uint32_t background_width;
    uint32_t background_height;
    uint32_t configured_width;
    uint32_t fallback_width;
    const volatile sig_atomic_t * stop_requested;
    int dispatch_error;
    bool desktop_ready_sent;
};

static bool stop_is_requested(const wayland_panel_t * panel)
{
    return panel->stop_requested != NULL && *panel->stop_requested;
}

static void registry_global(void * data, struct wl_registry * registry, uint32_t name,
                            const char * interface, uint32_t version)
{
    wayland_panel_t * panel = data;
    if(strcmp(interface, wl_compositor_interface.name) == 0 && panel->compositor == NULL) {
        uint32_t bind_version = version < 4 ? version : 4;
        panel->compositor = wl_registry_bind(registry, name, &wl_compositor_interface,
                                             bind_version);
    }
    else if(strcmp(interface, wl_shm_interface.name) == 0 && panel->shm == NULL) {
        panel->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    }
    else if(strcmp(interface, wl_output_interface.name) == 0 && panel->output == NULL) {
        uint32_t bind_version = version < 2 ? version : 2;
        panel->output = wl_registry_bind(registry, name, &wl_output_interface,
                                         bind_version);
    }
    else if(strcmp(interface, weston_desktop_shell_interface.name) == 0 &&
            panel->desktop_shell == NULL) {
        panel->desktop_shell = wl_registry_bind(registry, name,
                                                &weston_desktop_shell_interface, 1);
    }
}

static void registry_global_remove(void * data, struct wl_registry * registry, uint32_t name)
{
    (void)data;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

static void shell_configure(void * data, struct weston_desktop_shell * desktop_shell,
                            uint32_t edges, struct wl_surface * surface,
                            int32_t width, int32_t height)
{
    wayland_panel_t * panel = data;
    (void)desktop_shell;
    (void)edges;
    if(surface == panel->background_surface && width > 0 && height > 0) {
        panel->background_width = (uint32_t)width;
        panel->background_height = (uint32_t)height;
    }
    else if(surface == panel->surface && width > 0) {
        panel->configured_width = (uint32_t)width;
    }
}

static void shell_prepare_lock(void * data, struct weston_desktop_shell * desktop_shell)
{
    (void)data;
    /* This panel has no lock screen; the protocol requires an unlock reply. */
    weston_desktop_shell_unlock(desktop_shell);
}

static void shell_grab_cursor(void * data, struct weston_desktop_shell * desktop_shell,
                              uint32_t cursor)
{
    (void)data;
    (void)desktop_shell;
    (void)cursor;
}

static const struct weston_desktop_shell_listener desktop_shell_listener = {
    .configure = shell_configure,
    .prepare_lock_surface = shell_prepare_lock,
    .grab_cursor = shell_grab_cursor,
};

static void buffer_release(void * data, struct wl_buffer * wl_buffer)
{
    panel_buffer_t * buffer = data;
    (void)wl_buffer;
    buffer->busy = false;
}

static const struct wl_buffer_listener buffer_listener = {
    .release = buffer_release,
};

static void frame_done(void * data, struct wl_callback * callback, uint32_t time)
{
    wayland_panel_t * panel = data;
    (void)time;
    wl_callback_destroy(callback);
    if(panel->frame_callback == callback) panel->frame_callback = NULL;
    lv_display_flush_ready(panel->lv_display);
}

static const struct wl_callback_listener frame_listener = {
    .done = frame_done,
};

static int create_anonymous_file(size_t size)
{
    char path[] = "/tmp/lvgl-status-bar-XXXXXX";
    int fd = mkstemp(path);
    if(fd < 0) return -1;
    unlink(path);

    if(ftruncate(fd, (off_t)size) != 0) {
        int saved_errno = errno;
        close(fd);
        errno = saved_errno;
        return -1;
    }
    return fd;
}

static void destroy_buffers(panel_buffer_set_t * buffers)
{
    if(buffers == NULL) return;
    for(int i = 0; i < PANEL_BUFFER_COUNT; i++) {
        if(buffers->buffers[i].wl_buffer != NULL) {
            wl_buffer_destroy(buffers->buffers[i].wl_buffer);
        }
    }
    if(buffers->mapping != NULL) munmap(buffers->mapping, buffers->mapping_size);
    free(buffers);
}

static void retire_buffers(wayland_panel_t * panel, panel_buffer_set_t * buffers)
{
    if(buffers == NULL) return;
    buffers->next = panel->retired_buffers;
    panel->retired_buffers = buffers;
}

static void collect_retired_buffers(wayland_panel_t * panel)
{
    panel_buffer_set_t ** link = &panel->retired_buffers;
    while(*link != NULL) {
        panel_buffer_set_t * buffers = *link;
        bool busy = false;
        for(int i = 0; i < PANEL_BUFFER_COUNT; i++) {
            if(buffers->buffers[i].busy) busy = true;
        }
        if(busy) {
            link = &buffers->next;
        }
        else {
            *link = buffers->next;
            destroy_buffers(buffers);
        }
    }
}

static panel_buffer_set_t * create_buffers(wayland_panel_t * panel, uint32_t width,
                                           uint32_t height, int count)
{
    if(width == 0 || width > 8192 || height == 0 || height > 8192 ||
       count < 1 || count > PANEL_BUFFER_COUNT) {
        errno = EINVAL;
        return NULL;
    }
    const uint32_t stride = lv_draw_buf_width_to_stride(
        width, LV_COLOR_FORMAT_XRGB8888);
    const size_t buffer_size = (size_t)stride * height;
    if(buffer_size > (size_t)INT32_MAX / (size_t)count) {
        errno = EOVERFLOW;
        return NULL;
    }
    panel_buffer_set_t * buffers = calloc(1, sizeof(*buffers));
    if(buffers == NULL) return NULL;
    buffers->buffer_size = (uint32_t)buffer_size;
    buffers->mapping_size = buffer_size * (size_t)count;
    buffers->width = width;
    buffers->height = height;

    int fd = create_anonymous_file(buffers->mapping_size);
    if(fd < 0) goto error;

    buffers->mapping = mmap(NULL, buffers->mapping_size, PROT_READ | PROT_WRITE,
                            MAP_SHARED, fd, 0);
    if(buffers->mapping == MAP_FAILED) {
        int saved_errno = errno;
        buffers->mapping = NULL;
        close(fd);
        errno = saved_errno;
        goto error;
    }

    struct wl_shm_pool * pool = wl_shm_create_pool(panel->shm, fd,
                                                   (int32_t)buffers->mapping_size);
    close(fd);
    if(pool == NULL) goto error;

    for(int i = 0; i < count; i++) {
        const int32_t offset = (int32_t)(buffer_size * (size_t)i);
        buffers->buffers[i].pixels = (uint8_t *)buffers->mapping + offset;
        buffers->buffers[i].wl_buffer = wl_shm_pool_create_buffer(
            pool, offset, (int32_t)width, (int32_t)height, (int32_t)stride,
            WL_SHM_FORMAT_XRGB8888);
        if(buffers->buffers[i].wl_buffer == NULL) {
            wl_shm_pool_destroy(pool);
            goto error;
        }
        wl_buffer_add_listener(buffers->buffers[i].wl_buffer, &buffer_listener,
                               &buffers->buffers[i]);
    }
    wl_shm_pool_destroy(pool);
    return buffers;

error:
    {
        int saved_errno = errno != 0 ? errno : ENOMEM;
        destroy_buffers(buffers);
        errno = saved_errno;
    }
    return NULL;
}

static int create_background(wayland_panel_t * panel)
{
    panel_buffer_set_t * buffers = create_buffers(
        panel, panel->background_width, panel->background_height, 1);
    if(buffers == NULL) return -1;
    memset(buffers->mapping, 0, buffers->mapping_size);

    wl_surface_attach(panel->background_surface, buffers->buffers[0].wl_buffer, 0, 0);
    wl_surface_damage(panel->background_surface, 0, 0,
                      (int32_t)panel->background_width,
                      (int32_t)panel->background_height);
    wl_surface_commit(panel->background_surface);
    buffers->buffers[0].busy = true;
    retire_buffers(panel, panel->background_buffers);
    panel->background_buffers = buffers;
    return 0;
}

static void set_opaque_region(wayland_panel_t * panel, uint32_t width, uint32_t height)
{
    struct wl_region * opaque = wl_compositor_create_region(panel->compositor);
    if(opaque != NULL) {
        wl_region_add(opaque, 0, 0, (int32_t)width, (int32_t)height);
        wl_surface_set_opaque_region(panel->surface, opaque);
        wl_region_destroy(opaque);
    }
}

int wayland_panel_update(wayland_panel_t * panel)
{
    if(panel == NULL || panel->lv_display == NULL) {
        errno = EINVAL;
        return -1;
    }

    collect_retired_buffers(panel);
    if(panel->background_width != panel->background_buffers->width ||
       panel->background_height != panel->background_buffers->height) {
        if(create_background(panel) != 0) return -1;
    }

    const uint32_t width = panel->configured_width > 0 ? panel->configured_width :
                                                           panel->fallback_width;
    const uint32_t height = panel->buffers->height;
    if(width == panel->buffers->width) return 0;

    panel_buffer_set_t * buffers = create_buffers(panel, width, height, PANEL_BUFFER_COUNT);
    if(buffers == NULL) return -1;

    /* Called only between LVGL timer iterations. A configure can also arrive
     * inside flush_wait(), where replacing draw buffers would be unsafe. */
    if(panel->frame_callback != NULL) {
        wl_callback_destroy(panel->frame_callback);
        panel->frame_callback = NULL;
        lv_display_flush_ready(panel->lv_display);
    }
    retire_buffers(panel, panel->buffers);
    panel->buffers = buffers;
    lv_display_set_resolution(panel->lv_display, (int32_t)width, (int32_t)height);
    lv_display_set_buffers(panel->lv_display, buffers->buffers[0].pixels,
                           buffers->buffers[1].pixels, buffers->buffer_size,
                           LV_DISPLAY_RENDER_MODE_FULL);
    set_opaque_region(panel, width, height);
    lv_obj_invalidate(lv_display_get_screen_active(panel->lv_display));
    fprintf(stderr, "lvgl_status_bar: panel resized to %ux%u\n",
            (unsigned)width, (unsigned)height);
    return 0;
}

static void flush_display(lv_display_t * display, const lv_area_t * area, uint8_t * pixels)
{
    wayland_panel_t * panel = lv_display_get_driver_data(display);
    panel_buffer_t * buffer = NULL;
    for(int i = 0; i < PANEL_BUFFER_COUNT; i++) {
        if(panel->buffers->buffers[i].pixels == pixels) {
            buffer = &panel->buffers->buffers[i];
            break;
        }
    }

    if(buffer == NULL) {
        fprintf(stderr, "lvgl_status_bar: unknown LVGL draw buffer\n");
        lv_display_flush_ready(display);
        return;
    }
    if(buffer->busy) {
        fprintf(stderr, "lvgl_status_bar: compositor has not released a draw buffer\n");
    }

    panel->frame_callback = wl_surface_frame(panel->surface);
    if(panel->frame_callback == NULL) {
        lv_display_flush_ready(display);
        return;
    }
    wl_callback_add_listener(panel->frame_callback, &frame_listener, panel);
    wl_surface_attach(panel->surface, buffer->wl_buffer, 0, 0);
    wl_surface_damage(panel->surface, area->x1, area->y1,
                      lv_area_get_width(area), lv_area_get_height(area));
    wl_surface_commit(panel->surface);
    buffer->busy = true;

    if(!panel->desktop_ready_sent) {
        weston_desktop_shell_desktop_ready(panel->desktop_shell);
        panel->desktop_ready_sent = true;
        fprintf(stderr, "lvgl_status_bar: first panel frame committed; desktop ready\n");
    }
    if(wl_display_flush(panel->wl_display) < 0 && errno != EAGAIN) {
        panel->dispatch_error = errno != 0 ? errno : EIO;
    }
}

static void flush_wait(lv_display_t * display)
{
    wayland_panel_t * panel = lv_display_get_driver_data(display);

    while(panel->frame_callback != NULL && !stop_is_requested(panel)) {
        /* A finite timeout closes the signal-before-poll race during shutdown. */
        if(wayland_panel_dispatch(panel, PANEL_FLUSH_WAIT_TIMEOUT_MS) != 0) {
            panel->dispatch_error = errno != 0 ? errno : EIO;
            break;
        }
    }
}

wayland_panel_t * wayland_panel_create(uint32_t fallback_width, uint32_t height,
                                       const volatile sig_atomic_t * stop_requested)
{
    wayland_panel_t * panel = calloc(1, sizeof(*panel));
    if(panel == NULL) return NULL;
    panel->fallback_width = fallback_width;
    panel->stop_requested = stop_requested;

    panel->wl_display = wl_display_connect(NULL);
    if(panel->wl_display == NULL) {
        fprintf(stderr, "lvgl_status_bar: cannot connect to Wayland compositor\n");
        goto error;
    }

    panel->registry = wl_display_get_registry(panel->wl_display);
    wl_registry_add_listener(panel->registry, &registry_listener, panel);
    if(wl_display_roundtrip(panel->wl_display) < 0) goto error;

    if(panel->compositor == NULL || panel->shm == NULL || panel->output == NULL) {
        fprintf(stderr, "lvgl_status_bar: compositor, wl_shm, or wl_output is unavailable\n");
        goto error;
    }
    if(panel->desktop_shell == NULL) {
        fprintf(stderr,
                "lvgl_status_bar: weston_desktop_shell is unavailable; configure this "
                "program as the desktop-shell client\n");
        goto error;
    }

    weston_desktop_shell_add_listener(panel->desktop_shell, &desktop_shell_listener,
                                      panel);
    panel->background_surface = wl_compositor_create_surface(panel->compositor);
    panel->surface = wl_compositor_create_surface(panel->compositor);
    panel->grab_surface = wl_compositor_create_surface(panel->compositor);
    if(panel->background_surface == NULL || panel->surface == NULL ||
       panel->grab_surface == NULL) {
        goto error;
    }

    weston_desktop_shell_set_background(panel->desktop_shell, panel->output,
                                        panel->background_surface);
    weston_desktop_shell_set_panel_position(
        panel->desktop_shell, WESTON_DESKTOP_SHELL_PANEL_POSITION_TOP);
    weston_desktop_shell_set_panel(panel->desktop_shell, panel->output, panel->surface);
    weston_desktop_shell_set_grab_surface(panel->desktop_shell, panel->grab_surface);
    if(wl_display_roundtrip(panel->wl_display) < 0) goto error;

    if(panel->background_width == 0 || panel->background_height == 0 ||
       panel->background_width > 8192 || panel->background_height > 8192) {
        fprintf(stderr, "lvgl_status_bar: invalid background size %ux%u\n",
                panel->background_width, panel->background_height);
        goto error;
    }
    if(create_background(panel) != 0) {
        fprintf(stderr, "lvgl_status_bar: cannot create desktop background: %s\n",
                strerror(errno));
        goto error;
    }

    const uint32_t width = panel->configured_width > 0 ? panel->configured_width :
                                                           panel->fallback_width;
    if(width == 0 || width > 8192 || height == 0) {
        fprintf(stderr, "lvgl_status_bar: invalid panel size %ux%u\n", width, height);
        goto error;
    }
    panel->buffers = create_buffers(panel, width, height, PANEL_BUFFER_COUNT);
    if(panel->buffers == NULL) {
        fprintf(stderr, "lvgl_status_bar: cannot create Wayland SHM buffers: %s\n",
                strerror(errno));
        goto error;
    }
    fprintf(stderr, "lvgl_status_bar: panel %ux%u on the first Wayland output\n",
            width, height);

    set_opaque_region(panel, width, height);

    panel->lv_display = lv_display_create((int32_t)width, (int32_t)height);
    if(panel->lv_display == NULL) goto error;
    lv_display_set_default(panel->lv_display);
    lv_display_set_driver_data(panel->lv_display, panel);
    lv_display_set_color_format(panel->lv_display, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_flush_cb(panel->lv_display, flush_display);
    lv_display_set_flush_wait_cb(panel->lv_display, flush_wait);
    lv_display_set_buffers(panel->lv_display, panel->buffers->buffers[0].pixels,
                           panel->buffers->buffers[1].pixels,
                           panel->buffers->buffer_size,
                           LV_DISPLAY_RENDER_MODE_FULL);
    return panel;

error:
    wayland_panel_destroy(panel);
    return NULL;
}

int wayland_panel_dispatch(wayland_panel_t * panel, int timeout_ms)
{
    if(panel == NULL || panel->wl_display == NULL) return -1;
    if(panel->dispatch_error != 0) {
        errno = panel->dispatch_error;
        return -1;
    }

    while(wl_display_prepare_read(panel->wl_display) != 0) {
        if(wl_display_dispatch_pending(panel->wl_display) < 0) return -1;
    }

    int flush_result = wl_display_flush(panel->wl_display);
    if(flush_result < 0 && errno != EAGAIN) {
        wl_display_cancel_read(panel->wl_display);
        return -1;
    }
    struct pollfd descriptor = {
        .fd = wl_display_get_fd(panel->wl_display),
        .events = POLLIN | (flush_result < 0 && errno == EAGAIN ? POLLOUT : 0),
    };
    int poll_result = poll(&descriptor, 1, timeout_ms);
    if(poll_result < 0) {
        wl_display_cancel_read(panel->wl_display);
        return errno == EINTR ? 0 : -1;
    }
    if(poll_result == 0) {
        wl_display_cancel_read(panel->wl_display);
        return 0;
    }
    if(descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) {
        wl_display_cancel_read(panel->wl_display);
        return -1;
    }

    if(descriptor.revents & POLLIN) {
        if(wl_display_read_events(panel->wl_display) < 0) return -1;
    }
    else {
        wl_display_cancel_read(panel->wl_display);
    }

    if(descriptor.revents & POLLOUT) wl_display_flush(panel->wl_display);
    return wl_display_dispatch_pending(panel->wl_display) < 0 ? -1 : 0;
}

void wayland_panel_destroy(wayland_panel_t * panel)
{
    if(panel == NULL) return;

    if(panel->lv_display != NULL) {
        lv_display_delete(panel->lv_display);
        panel->lv_display = NULL;
    }
    if(panel->frame_callback != NULL) wl_callback_destroy(panel->frame_callback);
    destroy_buffers(panel->background_buffers);
    destroy_buffers(panel->buffers);
    while(panel->retired_buffers != NULL) {
        panel_buffer_set_t * buffers = panel->retired_buffers;
        panel->retired_buffers = buffers->next;
        destroy_buffers(buffers);
    }
    if(panel->surface != NULL) wl_surface_destroy(panel->surface);
    if(panel->background_surface != NULL) wl_surface_destroy(panel->background_surface);
    if(panel->grab_surface != NULL) wl_surface_destroy(panel->grab_surface);
    if(panel->desktop_shell != NULL) weston_desktop_shell_destroy(panel->desktop_shell);
    if(panel->output != NULL) wl_output_destroy(panel->output);
    if(panel->shm != NULL) wl_shm_destroy(panel->shm);
    if(panel->compositor != NULL) wl_compositor_destroy(panel->compositor);
    if(panel->registry != NULL) wl_registry_destroy(panel->registry);
    if(panel->wl_display != NULL) wl_display_disconnect(panel->wl_display);
    free(panel);
}
