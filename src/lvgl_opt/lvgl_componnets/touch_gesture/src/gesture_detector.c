#include "gesture_detector.h"

#include <stdlib.h>
#include <string.h>

#define NORMALIZED_MAX 10000

static int clamp_coordinate(int value)
{
    if(value < 0) return 0;
    if(value > NORMALIZED_MAX) return NORMALIZED_MAX;
    return value;
}

static gesture_action_t try_recognize(gesture_detector_t * detector,
                                      uint64_t now_ms)
{
    uint64_t duration = now_ms - detector->start_ms;
    int upward_distance = detector->start_y - detector->last_y;
    int horizontal_distance = abs(detector->last_x - detector->start_x);
    int minimum_distance = (int)(detector->distance_percent * 100U);
    int maximum_horizontal = (int)(detector->max_horizontal_percent * 100U);
    bool debounce_complete =
        !detector->has_triggered ||
        now_ms - detector->last_trigger_ms >= detector->debounce_ms;

    if(!detector->candidate ||
       duration > detector->max_duration_ms ||
       upward_distance < minimum_distance ||
       horizontal_distance > maximum_horizontal ||
       !debounce_complete) {
        return GESTURE_ACTION_NONE;
    }

    detector->candidate = false;
    detector->has_triggered = true;
    detector->last_trigger_ms = now_ms;
    return GESTURE_ACTION_HOME;
}

void gesture_detector_init(gesture_detector_t * detector)
{
    memset(detector, 0, sizeof(*detector));
    detector->edge_percent = 20;
    detector->distance_percent = 12;
    detector->max_horizontal_percent = 45;
    detector->max_duration_ms = 2500;
    detector->debounce_ms = 500;
}

void gesture_detector_cancel(gesture_detector_t * detector)
{
    detector->contact_was_down = false;
    detector->candidate = false;
}

gesture_action_t gesture_detector_update(gesture_detector_t * detector,
                                         bool contact_down,
                                         int normalized_x,
                                         int normalized_y,
                                         uint64_t now_ms)
{
    normalized_x = clamp_coordinate(normalized_x);
    normalized_y = clamp_coordinate(normalized_y);

    if(contact_down && !detector->contact_was_down) {
        int edge_start = NORMALIZED_MAX - (int)(detector->edge_percent * 100U);
        detector->candidate = normalized_y >= edge_start;
        detector->start_x = normalized_x;
        detector->start_y = normalized_y;
        detector->last_x = normalized_x;
        detector->last_y = normalized_y;
        detector->start_ms = now_ms;
    }
    else if(contact_down && detector->contact_was_down) {
        detector->last_x = normalized_x;
        detector->last_y = normalized_y;
        return try_recognize(detector, now_ms);
    }
    else if(!contact_down && detector->contact_was_down) {
        detector->last_x = normalized_x;
        detector->last_y = normalized_y;
        gesture_action_t action = try_recognize(detector, now_ms);

        detector->candidate = false;
        detector->contact_was_down = false;
        return action;
    }

    detector->contact_was_down = contact_down;
    return GESTURE_ACTION_NONE;
}
