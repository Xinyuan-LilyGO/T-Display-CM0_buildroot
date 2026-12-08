#ifndef LVGL_PHONE_GESTURE_DETECTOR_H
#define LVGL_PHONE_GESTURE_DETECTOR_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    GESTURE_ACTION_NONE = 0,
    GESTURE_ACTION_HOME
} gesture_action_t;

typedef struct {
    unsigned edge_percent;
    unsigned distance_percent;
    unsigned max_horizontal_percent;
    uint64_t max_duration_ms;
    uint64_t debounce_ms;

    bool contact_was_down;
    bool candidate;
    bool has_triggered;
    int start_x;
    int start_y;
    int last_x;
    int last_y;
    uint64_t start_ms;
    uint64_t last_trigger_ms;
} gesture_detector_t;

void gesture_detector_init(gesture_detector_t * detector);

void gesture_detector_cancel(gesture_detector_t * detector);

gesture_action_t gesture_detector_update(gesture_detector_t * detector,
                                         bool contact_down,
                                         int normalized_x,
                                         int normalized_y,
                                         uint64_t now_ms);

#endif
