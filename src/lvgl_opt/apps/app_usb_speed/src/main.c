#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <lvgl/lvgl.h>

#include "app_ui.h"
#include "usb_speed.h"
#include "driver_backends.h"
#include "simulator_settings.h"
#include "simulator_util.h"

static char * selected_backend;
static volatile sig_atomic_t stop_requested;
static void request_stop(int signal_number) { (void)signal_number; stop_requested = 1; }
extern simulator_settings_t settings;

static void print_usage(void)
{
    fprintf(stdout,
            "app_usb_speed [-b backend] [-f|-w] [-m] [-W width] [-H height] "
            "[-R rotation] [-B] [-V]\n");
}

static void configure_simulator(int argc, char ** argv)
{
    const char * env_width = getenv("LV_SIM_WINDOW_WIDTH");
    const char * env_height = getenv("LV_SIM_WINDOW_HEIGHT");
    int geometry_selected = 0;
    int window_mode_selected = 0;
    int option;

    selected_backend = NULL;
    driver_backends_register();
    settings.window_width = (uint32_t)atoi(env_width ? env_width : "568");
    settings.window_height = (uint32_t)atoi(env_height ? env_height : "1232");
    settings.fullscreen = false;
    settings.maximize = false;

    while((option = getopt(argc, argv, "b:fmwW:H:R:BVh")) != -1) {
        switch(option) {
            case 'b':
                if(driver_backends_is_supported(optarg) == 0) {
                    die("Unsupported backend: %s\n", optarg);
                }
                selected_backend = optarg;
                break;
            case 'f':
                settings.fullscreen = true;
                settings.maximize = false;
                window_mode_selected = 1;
                break;
            case 'm':
                settings.fullscreen = false;
                settings.maximize = true;
                window_mode_selected = 1;
                break;
            case 'w':
                settings.fullscreen = false;
                settings.maximize = false;
                window_mode_selected = 1;
                break;
            case 'W':
                settings.window_width = (uint32_t)atoi(optarg);
                geometry_selected = 1;
                break;
            case 'H':
                settings.window_height = (uint32_t)atoi(optarg);
                geometry_selected = 1;
                break;
            case 'R': {
                int rotation = atoi(optarg);
                if(rotation == 0) settings.rotation = LV_DISPLAY_ROTATION_0;
                else if(rotation == 90) settings.rotation = LV_DISPLAY_ROTATION_90;
                else if(rotation == 180) settings.rotation = LV_DISPLAY_ROTATION_180;
                else if(rotation == 270) settings.rotation = LV_DISPLAY_ROTATION_270;
                else die("Rotation must be 0, 90, 180, or 270.\n");
                break;
            }
            case 'B':
                driver_backends_print_supported();
                exit(EXIT_SUCCESS);
            case 'V':
                fprintf(stdout, "%d.%d.%d-%s\n", LVGL_VERSION_MAJOR,
                        LVGL_VERSION_MINOR, LVGL_VERSION_PATCH, LVGL_VERSION_INFO);
                exit(EXIT_SUCCESS);
            case 'h':
                print_usage();
                exit(EXIT_SUCCESS);
            default:
                print_usage();
                exit(EXIT_FAILURE);
        }
    }

    /* Match app_gnss: normal launches use the compositor work area, while an
     * explicitly selected geometry remains a resizable preview window. */
    if(!window_mode_selected && !geometry_selected) settings.maximize = true;
}

int main(int argc, char ** argv)
{
    configure_simulator(argc, argv);
    lv_init();

    if(driver_backends_init_backend(selected_backend) == -1) {
        die("Failed to initialize display backend.\n");
    }

    if(settings.rotation) {
        lv_display_set_rotation(NULL, settings.rotation);
    }

#if LV_USE_EVDEV
    if(driver_backends_init_backend("EVDEV") == -1) {
        die("Failed to initialize evdev.\n");
    }
#endif

    signal(SIGINT, request_stop);
    signal(SIGTERM, request_stop);
    app_ui_create();
    /* Wayland may deinitialize LVGL before exit(), so the exit hook must only
     * stop the storage worker and must not touch deleted UI objects. */
    atexit(usb_speed_shutdown);

    while(!stop_requested) {
        uint32_t delay_ms = lv_timer_handler();
        if(delay_ms == LV_NO_TIMER_READY) delay_ms = LV_DEF_REFR_PERIOD;
        usleep(delay_ms * 1000);
    }

    app_ui_destroy();
    return 0;
}
