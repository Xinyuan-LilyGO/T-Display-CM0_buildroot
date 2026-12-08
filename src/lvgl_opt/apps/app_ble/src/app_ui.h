#ifndef APP_UI_H
#define APP_UI_H

#include "ble_backend.h"

void app_ui_create(ble_backend_t * backend);
void app_ui_destroy(void);
bool app_ui_exit_requested(void);

#endif
