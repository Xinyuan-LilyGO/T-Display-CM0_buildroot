#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <lvgl/lvgl.h>

#include "app_ui.h"
#include "driver_backends.h"
#include "simulator_settings.h"
#include "simulator_util.h"

static char * selected_backend;
extern simulator_settings_t settings;

static void print_usage(void)
{
    fprintf(stdout,
            "app_keyboard [-b backend] [-f|-w] [-m] [-W width] [-H height] "
            "[-R rotation] [-B] [-V]\n");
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
    settings.fullscreen = true;
    settings.maximize = false;

    while((option = getopt(argc, argv, "b:fmwW:H:R:BVh")) != -1) {
        switch(option) {
            case 'b':
                if(driver_backends_is_supported(optarg) == 0)
                    die("Unsupported backend: %s\n", optarg);
                selected_backend = optarg;
                break;
            case 'f':
                settings.fullscreen = true;
                settings.maximize = false;
                break;
            case 'm':
                settings.fullscreen = false;
                settings.maximize = true;
                break;
            case 'w':
                settings.fullscreen = false;
                settings.maximize = false;
                break;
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
    lv_obj_t * text_area;
    lv_group_t * group;

    configure_simulator(argc, argv);
    lv_init();

    if(driver_backends_init_backend(selected_backend) == -1)
        die("Failed to initialize display backend.\n");
    if(settings.rotation) lv_display_set_rotation(NULL, settings.rotation);

    text_area = app_ui_create();
    group = lv_group_get_default();
    if(group != NULL) {
        lv_group_focus_obj(text_area);
        lv_group_set_editing(group, true);
    }

    while(1) {
        uint32_t delay_ms = lv_timer_handler();
        if(delay_ms == LV_NO_TIMER_READY) delay_ms = LV_DEF_REFR_PERIOD;
        usleep(delay_ms * 1000);
    }

    return 0;
}
