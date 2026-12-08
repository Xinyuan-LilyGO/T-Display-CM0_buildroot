#include "status_bar_ui.h"
#include "wayland_panel.h"

#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <lvgl/lvgl.h>

static volatile sig_atomic_t stop_requested;

static void handle_signal(int signal_number)
{
    (void)signal_number;
    stop_requested = 1;
}

static uint32_t monotonic_milliseconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)((uint64_t)now.tv_sec * 1000U + (uint64_t)now.tv_nsec / 1000000U);
}

static void print_usage(const char * program)
{
    fprintf(stdout, "Usage: %s [-W fallback-width] [-H panel-height]\n", program);
}

int main(int argc, char ** argv)
{
    uint32_t fallback_width = 568;
    uint32_t panel_height = 40;
    int option;
    while((option = getopt(argc, argv, "W:H:h")) != -1) {
        switch(option) {
            case 'W': fallback_width = (uint32_t)strtoul(optarg, NULL, 10); break;
            case 'H': panel_height = (uint32_t)strtoul(optarg, NULL, 10); break;
            case 'h': print_usage(argv[0]); return EXIT_SUCCESS;
            default: print_usage(argv[0]); return EXIT_FAILURE;
        }
    }
    if(fallback_width == 0 || fallback_width > 8192 ||
       panel_height < 24 || panel_height > 128) {
        fprintf(stderr, "lvgl_status_bar: invalid panel dimensions\n");
        return EXIT_FAILURE;
    }

    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = handle_signal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);

    lv_init();
    lv_tick_set_cb(monotonic_milliseconds);

    wayland_panel_t * panel = wayland_panel_create(fallback_width, panel_height,
                                                   &stop_requested);
    if(panel == NULL) return EXIT_FAILURE;

    const char * wifi_interface = getenv("STATUS_BAR_WIFI_IFACE");
    const char * battery_name = getenv("STATUS_BAR_BATTERY");
    status_bar_ui_create(wifi_interface, battery_name);

    /* Submit the panel before entering the regular timer loop so the desktop
     * shell handshake does not depend on the first timer deadline. */
    lv_refr_now(NULL);

    int result = EXIT_SUCCESS;
    while(!stop_requested) {
        if(wayland_panel_update(panel) != 0) {
            fprintf(stderr, "lvgl_status_bar: cannot apply output size: %s\n",
                    strerror(errno));
            result = EXIT_FAILURE;
            break;
        }
        uint32_t timeout = lv_timer_handler();
        if(stop_requested) break;
        if(timeout == LV_NO_TIMER_READY || timeout > 100) timeout = 100;
        if(wayland_panel_dispatch(panel, (int)timeout) != 0) {
            fprintf(stderr, "lvgl_status_bar: Wayland connection closed: %s\n",
                    strerror(errno));
            result = EXIT_FAILURE;
            break;
        }
    }

    wayland_panel_destroy(panel);
    lv_deinit();
    return result;
}
