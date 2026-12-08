#ifndef LVGL_PHONE_LAUNCHER_CONTROL_H
#define LVGL_PHONE_LAUNCHER_CONTROL_H

typedef enum {
    LAUNCHER_CONTROL_NONE = 0,
    LAUNCHER_CONTROL_HOME
} launcher_control_command_t;

typedef void (*launcher_control_handler_t)(launcher_control_command_t command,
                                           void * user_data);

int launcher_control_start(const char * socket_path,
                           launcher_control_handler_t handler,
                           void * user_data);
void launcher_control_stop(void);

#endif
