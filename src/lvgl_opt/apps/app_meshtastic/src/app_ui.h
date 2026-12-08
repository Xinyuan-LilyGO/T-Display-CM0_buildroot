#ifndef MESHTASTIC_APP_UI_H
#define MESHTASTIC_APP_UI_H
#include "mesh_backend.h"
void app_ui_create(mesh_backend_t * backend);
void app_ui_destroy(void);
bool app_ui_exit_requested(void);
/* Map-only touch hooks. Coordinates use the same space as LVGL pointer input. */
bool app_ui_map_touch_allowed(int x, int y);
bool app_ui_map_pinch_begin(void);
bool app_ui_map_pinch_active(void);
void app_ui_map_pinch_update(double scale);
void app_ui_map_pinch_end(bool commit);
#endif
