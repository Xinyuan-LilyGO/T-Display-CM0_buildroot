#define _DEFAULT_SOURCE
#include <errno.h>
#include <stdio.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

#include <lvgl/lvgl.h>

#include "app_ui.h"
#include "map_touch.h"
#include "driver_backends.h"
#include "simulator_settings.h"
#include "simulator_util.h"

static char * selected_backend;
static volatile sig_atomic_t stopping;
static void request_stop(int signal_number) { (void)signal_number; stopping = 1; }
extern simulator_settings_t settings;

static void print_usage(void)
{
    fprintf(stdout,
            "app_meshtastic [-b backend] [-m|-w] [-W width] [-H height] "
            "[-R rotation] [-B] [-V]\n"
            "Default: maximized usable area, keeping the system status bar visible.\n"
            "MESHTASTIC_STATE_DIR optionally selects the settings directory.\n");
}

static uint32_t parse_dimension(const char * text)
{
    char * end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if(errno || end == text || *end != '\0' || value < 240 || value > 16384)
        die("Window dimensions must be between 240 and 16384.\n");
    return (uint32_t)value;
}

static void configure_simulator(int argc, char ** argv)
{
    const char * env_width = getenv("LV_SIM_WINDOW_WIDTH");
    const char * env_height = getenv("LV_SIM_WINDOW_HEIGHT");
    int option;

    selected_backend = NULL;
    driver_backends_register();
    settings.window_width = parse_dimension(env_width ? env_width : "568");
    settings.window_height = parse_dimension(env_height ? env_height : "1232");
    settings.fullscreen = false;
    settings.maximize = true;

    while((option = getopt(argc, argv, "b:mwW:H:R:BVh")) != -1) {
        switch(option) {
            case 'b':
                if(driver_backends_is_supported(optarg) == 0)
                    die("Unsupported backend: %s\n", optarg);
                selected_backend = optarg;
                break;
            case 'm':
                settings.fullscreen = false;
                settings.maximize = true;
                break;
            case 'w':
                settings.fullscreen = false;
                settings.maximize = false;
                break;
            case 'W': settings.window_width = parse_dimension(optarg); break;
            case 'H': settings.window_height = parse_dimension(optarg); break;
            case 'R': {
                char * end;
                long rotation = strtol(optarg, &end, 10);
                if(end == optarg || *end != '\0')
                    die("Rotation must be 0, 90, 180, or 270.\n");
                if(rotation == 0) settings.rotation = LV_DISPLAY_ROTATION_0;
                else if(rotation == 90) settings.rotation = LV_DISPLAY_ROTATION_90;
                else if(rotation == 180) settings.rotation = LV_DISPLAY_ROTATION_180;
                else if(rotation == 270) settings.rotation = LV_DISPLAY_ROTATION_270;
                else die("Rotation must be 0, 90, 180, or 270.\n");
                break;
            }
            case 'B': driver_backends_print_supported(); exit(EXIT_SUCCESS);
            case 'V':
                fprintf(stdout, "%d.%d.%d-%s\n", LVGL_VERSION_MAJOR,
                        LVGL_VERSION_MINOR, LVGL_VERSION_PATCH, LVGL_VERSION_INFO);
                exit(EXIT_SUCCESS);
            case 'h': print_usage(); exit(EXIT_SUCCESS);
            default: print_usage(); exit(EXIT_FAILURE);
        }
    }
}

int main(int argc, char ** argv)
{
    configure_simulator(argc, argv);
    lv_init();

    if(driver_backends_init_backend(selected_backend) == -1)
        die("Failed to initialize display backend.\n");
    if(settings.rotation) lv_display_set_rotation(NULL, settings.rotation);

#if LV_USE_EVDEV
    if(driver_backends_init_backend("EVDEV") == -1)
        die("Failed to initialize evdev.\n");
#endif

    signal(SIGINT, request_stop);
    signal(SIGTERM, request_stop);
    mesh_backend_t * backend = mesh_backend_create();
    app_ui_create(backend);
    map_touch_poll();
    while(!stopping && !app_ui_exit_requested()) {
        uint32_t delay_ms = lv_timer_handler();
        map_touch_poll();
        if(delay_ms == LV_NO_TIMER_READY) delay_ms = LV_DEF_REFR_PERIOD;
        if(delay_ms > 50) delay_ms = 50;
        usleep(delay_ms * 1000);
    }
    map_touch_destroy();
    app_ui_destroy();
    mesh_backend_destroy(backend);
    return 0;
}
