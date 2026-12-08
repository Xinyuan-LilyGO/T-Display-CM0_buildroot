#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <lvgl/lvgl.h>

#include "app_ui.h"
#include "app_shutdown.h"
#include "display_guard.h"
#include "lora_backend.h"
#include "driver_backends.h"
#include "simulator_settings.h"
#include "simulator_util.h"
#if LV_USE_WAYLAND
#include <src/drivers/wayland/lv_wayland_private.h>
#endif

static char * selected_backend;
extern simulator_settings_t settings;

#if LV_USE_WAYLAND
static bool display_connection_failed(void)
{
    return lv_wl_ctx.wl_display && wl_display_get_error(lv_wl_ctx.wl_display);
}
#endif

static void print_usage(void)
{
    fprintf(stdout, "app_lora_radio [-b backend] [-f|-m|-w] [-W width] [-H height] [-R rotation] [-B] [-V]\n");
}

static void configure_simulator(int argc, char ** argv)
{
    const char * env_width = getenv("LV_SIM_WINDOW_WIDTH");
    const char * env_height = getenv("LV_SIM_WINDOW_HEIGHT");
    int option;
    selected_backend = NULL;
    driver_backends_register();
    settings.window_width = (uint32_t)atoi(env_width ? env_width : "568");
    settings.window_height = (uint32_t)atoi(env_height ? env_height : "1232");
    settings.fullscreen = false;
    settings.maximize = true;
    while((option = getopt(argc, argv, "b:fmwW:H:R:BVh")) != -1) {
        switch(option) {
            case 'b':
                if(driver_backends_is_supported(optarg) == 0) die("Unsupported backend: %s\n", optarg);
                selected_backend = optarg;
                break;
            case 'f': settings.fullscreen = true; settings.maximize = false; break;
            case 'm': settings.fullscreen = false; settings.maximize = true; break;
            case 'w': settings.fullscreen = false; settings.maximize = false; break;
            case 'W': settings.window_width = (uint32_t)atoi(optarg); break;
            case 'H': settings.window_height = (uint32_t)atoi(optarg); break;
            case 'R': {
                int rotation = atoi(optarg);
                if(rotation == 0) settings.rotation = LV_DISPLAY_ROTATION_0;
                else if(rotation == 90) settings.rotation = LV_DISPLAY_ROTATION_90;
                else if(rotation == 180) settings.rotation = LV_DISPLAY_ROTATION_180;
                else if(rotation == 270) settings.rotation = LV_DISPLAY_ROTATION_270;
                else die("Rotation must be 0, 90, 180, or 270.\n");
                break;
            }
            case 'B': driver_backends_print_supported(); exit(EXIT_SUCCESS);
            case 'V': fprintf(stdout, "%d.%d.%d-%s\n", LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH, LVGL_VERSION_INFO); exit(EXIT_SUCCESS);
            case 'h': print_usage(); exit(EXIT_SUCCESS);
            default: print_usage(); exit(EXIT_FAILURE);
        }
    }
}

int main(int argc, char ** argv)
{
    configure_simulator(argc, argv);
    if(app_shutdown_install() < 0) die("Failed to install exit handlers.\n");
    lv_init();
    if(driver_backends_init_backend(selected_backend) == -1) die("Failed to initialize display backend.\n");
    if(settings.rotation) lv_display_set_rotation(NULL, settings.rotation);
#if LV_USE_EVDEV
    if(driver_backends_init_backend("EVDEV") == -1) die("Failed to initialize evdev.\n");
#endif
#if LV_USE_WAYLAND
    if(lv_wl_ctx.wl_display) lora_display_guard_init(lv_display_get_default(), display_connection_failed);
#endif
    app_ui_create();
    int result = EXIT_SUCCESS;
    while(!app_shutdown_requested()) {
        uint32_t delay_ms = lv_timer_handler();
#if LV_USE_WAYLAND
        if(display_connection_failed()) {
            fprintf(stderr, "[lora_radio] Wayland connection lost; exiting\n");
            result = EXIT_FAILURE;
            break;
        }
#endif
        if(app_shutdown_requested()) break;
        if(delay_ms == LV_NO_TIMER_READY) delay_ms = LV_DEF_REFR_PERIOD;
        lora_backend_wait(delay_ms);
    }
    app_shutdown_begin();
    app_ui_destroy();
    return result;
}
