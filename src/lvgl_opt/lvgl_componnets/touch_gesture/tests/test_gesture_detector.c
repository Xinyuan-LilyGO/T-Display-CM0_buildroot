#include "gesture_detector.h"

#include <stdio.h>
#include <stdlib.h>

static void expect_action(const char * name,
                          gesture_action_t actual,
                          gesture_action_t expected)
{
    if(actual != expected) {
        fprintf(stderr, "%s: expected %d, got %d", name, expected, actual);
        fputc(10, stderr);
        exit(EXIT_FAILURE);
    }
}

static gesture_action_t swipe(gesture_detector_t * detector,
                              int start_x,
                              int start_y,
                              int end_x,
                              int end_y,
                              uint64_t start_ms,
                              uint64_t end_ms)
{
    expect_action("touch down",
                  gesture_detector_update(detector, true, start_x, start_y, start_ms),
                  GESTURE_ACTION_NONE);
    gesture_action_t move_action =
        gesture_detector_update(detector, true, end_x, end_y, end_ms - 1);
    gesture_action_t release_action =
        gesture_detector_update(detector, false, end_x, end_y, end_ms);
    if(move_action != GESTURE_ACTION_NONE) {
        expect_action("release after trigger", release_action, GESTURE_ACTION_NONE);
        return move_action;
    }
    return release_action;
}

static gesture_action_t swipe_on_release(gesture_detector_t * detector,
                                         int start_x,
                                         int start_y,
                                         int end_x,
                                         int end_y,
                                         uint64_t start_ms,
                                         uint64_t end_ms)
{
    expect_action("touch down",
                  gesture_detector_update(detector, true, start_x, start_y, start_ms),
                  GESTURE_ACTION_NONE);
    return gesture_detector_update(detector, false, end_x, end_y, end_ms);
}

int main(void)
{
    gesture_detector_t detector;

    gesture_detector_init(&detector);
    expect_action("valid bottom swipe",
                  swipe(&detector, 5000, 9500, 5200, 6000, 1000, 1500),
                  GESTURE_ACTION_HOME);

    gesture_detector_init(&detector);
    expect_action("release frame carries final position",
                  swipe_on_release(&detector, 5000, 9500, 5000, 5000, 1000, 1300),
                  GESTURE_ACTION_HOME);

    gesture_detector_init(&detector);
    expect_action("must start at bottom",
                  swipe(&detector, 5000, 7000, 5000, 3000, 1000, 1400),
                  GESTURE_ACTION_NONE);

    gesture_detector_init(&detector);
    expect_action("minimum upward distance",
                  swipe(&detector, 5000, 9500, 5000, 8500, 1000, 1300),
                  GESTURE_ACTION_NONE);

    gesture_detector_init(&detector);
    expect_action("horizontal rejection",
                  swipe(&detector, 1000, 9500, 8000, 5000, 1000, 1400),
                  GESTURE_ACTION_NONE);

    gesture_detector_init(&detector);
    expect_action("duration rejection",
                  swipe(&detector, 5000, 9500, 5000, 5000, 1000, 4000),
                  GESTURE_ACTION_NONE);

    gesture_detector_init(&detector);
    expect_action("first swipe",
                  swipe(&detector, 5000, 9500, 5000, 5000, 1000, 1300),
                  GESTURE_ACTION_HOME);
    expect_action("debounce",
                  swipe(&detector, 5000, 9500, 5000, 5000, 1400, 1600),
                  GESTURE_ACTION_NONE);
    expect_action("after debounce",
                  swipe(&detector, 5000, 9500, 5000, 5000, 1900, 2200),
                  GESTURE_ACTION_HOME);

    gesture_detector_init(&detector);
    expect_action("cancel touch down",
                  gesture_detector_update(&detector, true, 5000, 9500, 1000),
                  GESTURE_ACTION_NONE);
    expect_action("cancel touch move",
                  gesture_detector_update(&detector, true, 5000, 8500, 1200),
                  GESTURE_ACTION_NONE);
    gesture_detector_cancel(&detector);
    expect_action("cancel prevents release action",
                  gesture_detector_update(&detector, false, 5000, 5000, 1300),
                  GESTURE_ACTION_NONE);
    expect_action("gesture works after cancel",
                  swipe(&detector, 5000, 9500, 5000, 5000, 2000, 2300),
                  GESTURE_ACTION_HOME);

    puts("gesture detector tests passed");
    return EXIT_SUCCESS;
}
