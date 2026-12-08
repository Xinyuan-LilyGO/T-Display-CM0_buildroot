#ifndef MESHTASTIC_MAP_TOUCH_H
#define MESHTASTIC_MAP_TOUCH_H
/* Call on the UI thread after display creation and before UI destruction. */
void map_touch_poll(void);
void map_touch_destroy(void);
#endif
