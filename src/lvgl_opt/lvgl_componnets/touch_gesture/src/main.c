#define _GNU_SOURCE

#include "gesture_detector.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define NORMALIZED_MAX 10000
#define MAX_EVENT_DEVICES 64
#define MAX_DEVICE_PATH 128
#define MAX_TOUCH_SLOTS 64
#define BITS_PER_WORD (sizeof(unsigned long) * 8U)
#define BIT_ARRAY_SIZE(maximum) (((maximum) + BITS_PER_WORD) / BITS_PER_WORD)

typedef struct {
    const char * device_path;
    const char * socket_path;
    unsigned rotation;
    bool verbose;
    gesture_detector_t detector;
} settings_t;

typedef struct {
    char path[MAX_DEVICE_PATH];
    char name[256];
    bool multitouch;
    int current_slot;
    int tracked_slot;
    int slot_min;
    int slot_count;
    bool slot_active[MAX_TOUCH_SLOTS];
    unsigned active_contacts;
    bool gesture_blocked;
    bool contact_down;
    bool have_x;
    bool have_y;
    int raw_x;
    int raw_y;
    struct input_absinfo x_axis;
    struct input_absinfo y_axis;
} touch_device_t;

static volatile sig_atomic_t stop_requested;

static bool bit_is_set(const unsigned long * bits, unsigned bit)
{
    return (bits[bit / BITS_PER_WORD] & (1UL << (bit % BITS_PER_WORD))) != 0;
}

static void log_line(const char * level, const char * message)
{
    fprintf(stderr, "lvgl-phone-gesture: %s: %s", level, message);
    fputc(10, stderr);
}

static uint64_t monotonic_ms(void)
{
    struct timespec now;
    if(clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    return (uint64_t)now.tv_sec * 1000U + (uint64_t)now.tv_nsec / 1000000U;
}

static bool contains_touch(const char * text)
{
    static const char token[] = "touch";
    size_t token_index = 0;

    for(size_t i = 0; text[i] != 0; i++) {
        int character = tolower((unsigned char)text[i]);
        if(character == token[token_index]) {
            token_index++;
            if(token[token_index] == 0) return true;
        }
        else {
            token_index = character == token[0] ? 1U : 0U;
        }
    }
    return false;
}

static bool read_axis(int fd, unsigned code, struct input_absinfo * info)
{
    if(ioctl(fd, EVIOCGABS(code), info) != 0) return false;
    return info->maximum > info->minimum;
}

static bool probe_touch_device(int fd, const char * path, touch_device_t * device)
{
    unsigned long event_bits[BIT_ARRAY_SIZE(EV_MAX)] = { 0 };
    unsigned long key_bits[BIT_ARRAY_SIZE(KEY_MAX)] = { 0 };
    unsigned long abs_bits[BIT_ARRAY_SIZE(ABS_MAX)] = { 0 };
    unsigned long property_bits[BIT_ARRAY_SIZE(INPUT_PROP_MAX)] = { 0 };

    if(ioctl(fd, EVIOCGBIT(0, sizeof(event_bits)), event_bits) < 0 ||
       !bit_is_set(event_bits, EV_ABS) ||
       !bit_is_set(event_bits, EV_KEY)) {
        return false;
    }

    if(ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key_bits)), key_bits) < 0 ||
       ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs_bits)), abs_bits) < 0 ||
       !bit_is_set(key_bits, BTN_TOUCH)) {
        return false;
    }

    memset(device, 0, sizeof(*device));
    device->current_slot = -1;
    device->tracked_slot = -1;
    snprintf(device->path, sizeof(device->path), "%s", path);
    if(ioctl(fd, EVIOCGNAME(sizeof(device->name)), device->name) < 0) {
        snprintf(device->name, sizeof(device->name), "unknown touchscreen");
    }

    bool direct = false;
    if(ioctl(fd, EVIOCGPROP(sizeof(property_bits)), property_bits) >= 0) {
        direct = bit_is_set(property_bits, INPUT_PROP_DIRECT);
    }
    if(!direct && !contains_touch(device->name)) return false;

    bool has_multitouch_positions =
        bit_is_set(abs_bits, ABS_MT_POSITION_X) &&
        bit_is_set(abs_bits, ABS_MT_POSITION_Y);
    if(has_multitouch_positions && !bit_is_set(abs_bits, ABS_MT_SLOT)) {
        return false;
    }
    device->multitouch = has_multitouch_positions;

    if(device->multitouch) {
        struct input_absinfo slot_axis;
        if(ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &slot_axis) != 0 ||
           slot_axis.maximum < slot_axis.minimum) {
            return false;
        }

        int64_t slot_count =
            (int64_t)slot_axis.maximum - slot_axis.minimum + 1;
        if(slot_count > MAX_TOUCH_SLOTS) return false;

        device->slot_min = slot_axis.minimum;
        device->slot_count = (int)slot_count;
        if(slot_axis.value >= slot_axis.minimum &&
           slot_axis.value <= slot_axis.maximum) {
            device->current_slot = slot_axis.value - slot_axis.minimum;
        }

        if(!read_axis(fd, ABS_MT_POSITION_X, &device->x_axis) ||
           !read_axis(fd, ABS_MT_POSITION_Y, &device->y_axis)) {
            return false;
        }

        int32_t slot_values[MAX_TOUCH_SLOTS + 1] = { ABS_MT_TRACKING_ID };
        size_t slot_values_size =
            (size_t)(device->slot_count + 1) * sizeof(slot_values[0]);
        if(ioctl(fd, EVIOCGMTSLOTS(slot_values_size), slot_values) < 0) {
            return false;
        }
        for(int slot = 0; slot < device->slot_count; slot++) {
            if(slot_values[slot + 1] >= 0) {
                device->slot_active[slot] = true;
                device->active_contacts++;
            }
        }
        device->gesture_blocked = device->active_contacts > 0;
        return true;
    }

    if(!bit_is_set(abs_bits, ABS_X) || !bit_is_set(abs_bits, ABS_Y)) return false;
    if(!read_axis(fd, ABS_X, &device->x_axis) ||
       !read_axis(fd, ABS_Y, &device->y_axis)) {
        return false;
    }

    unsigned long current_key_bits[BIT_ARRAY_SIZE(KEY_MAX)] = { 0 };
    if(ioctl(fd, EVIOCGKEY(sizeof(current_key_bits)), current_key_bits) >= 0 &&
       bit_is_set(current_key_bits, BTN_TOUCH)) {
        device->contact_down = true;
        device->gesture_blocked = true;
    }
    return true;
}

static int open_touch_device(const char * requested_path, touch_device_t * device)
{
    if(requested_path != NULL) {
        int fd = open(requested_path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if(fd < 0) {
            fprintf(stderr, "lvgl-phone-gesture: cannot open %s: %s",
                    requested_path, strerror(errno));
            fputc(10, stderr);
            return -1;
        }
        if(!probe_touch_device(fd, requested_path, device)) {
            fprintf(stderr, "lvgl-phone-gesture: %s is not a supported touchscreen",
                    requested_path);
            fputc(10, stderr);
            close(fd);
            return -1;
        }
        return fd;
    }

    for(int index = 0; index < MAX_EVENT_DEVICES; index++) {
        char path[MAX_DEVICE_PATH];
        snprintf(path, sizeof(path), "/dev/input/event%d", index);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if(fd < 0) continue;
        if(probe_touch_device(fd, path, device)) return fd;
        close(fd);
    }
    return -1;
}

static int normalize_axis(int value, const struct input_absinfo * axis)
{
    int64_t range = (int64_t)axis->maximum - axis->minimum;
    int64_t position = (int64_t)value - axis->minimum;
    if(position < 0) position = 0;
    if(position > range) position = range;
    return (int)(position * NORMALIZED_MAX / range);
}

static void rotate_coordinates(unsigned rotation, int * x, int * y)
{
    int old_x = *x;
    int old_y = *y;

    switch(rotation) {
        case 90:
            *x = NORMALIZED_MAX - old_y;
            *y = old_x;
            break;
        case 180:
            *x = NORMALIZED_MAX - old_x;
            *y = NORMALIZED_MAX - old_y;
            break;
        case 270:
            *x = old_y;
            *y = NORMALIZED_MAX - old_x;
            break;
        default:
            break;
    }
}

static bool send_home_command(int socket_fd, const char * socket_path)
{
    struct sockaddr_un address;
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;

    if(strlen(socket_path) >= sizeof(address.sun_path)) {
        log_line("error", "control socket path is too long");
        return false;
    }

    snprintf(address.sun_path, sizeof(address.sun_path), "%s", socket_path);
    ssize_t sent = sendto(socket_fd,
                          "HOME",
                          4,
                          MSG_NOSIGNAL,
                          (const struct sockaddr *)&address,
                          sizeof(address));
    if(sent != 4) {
        fprintf(stderr, "lvgl-phone-gesture: cannot send HOME to %s: %s",
                socket_path, strerror(errno));
        fputc(10, stderr);
        return false;
    }
    return true;
}

static void reset_contact(touch_device_t * device, gesture_detector_t * detector)
{
    device->gesture_blocked =
        device->multitouch ? device->active_contacts > 0 : device->contact_down;
    device->tracked_slot = -1;
    device->have_x = false;
    device->have_y = false;
    gesture_detector_cancel(detector);
}

static gesture_action_t process_event(touch_device_t * device,
                                      gesture_detector_t * detector,
                                      const struct input_event * event,
                                      unsigned rotation)
{
    if(event->type == EV_ABS) {
        if(device->multitouch) {
            if(event->code == ABS_MT_SLOT) {
                int slot = event->value - device->slot_min;
                device->current_slot =
                    slot >= 0 && slot < device->slot_count ? slot : -1;
            }
            else if(device->current_slot >= 0 &&
                    event->code == ABS_MT_TRACKING_ID) {
                int slot = device->current_slot;
                bool active = event->value >= 0;

                if(active && !device->slot_active[slot]) {
                    device->slot_active[slot] = true;
                    device->active_contacts++;

                    if(device->active_contacts == 1 && !device->gesture_blocked) {
                        device->tracked_slot = slot;
                        device->contact_down = true;
                        device->have_x = false;
                        device->have_y = false;
                    }
                    else {
                        device->gesture_blocked = true;
                        device->contact_down = false;
                        gesture_detector_cancel(detector);
                    }
                }
                else if(!active && device->slot_active[slot]) {
                    device->slot_active[slot] = false;
                    if(device->active_contacts > 0) device->active_contacts--;
                    if(slot == device->tracked_slot) device->contact_down = false;
                }
            }
            else if(!device->gesture_blocked &&
                    device->current_slot == device->tracked_slot &&
                    event->code == ABS_MT_POSITION_X) {
                device->raw_x = event->value;
                device->have_x = true;
            }
            else if(!device->gesture_blocked &&
                    device->current_slot == device->tracked_slot &&
                    event->code == ABS_MT_POSITION_Y) {
                device->raw_y = event->value;
                device->have_y = true;
            }
        }
        else if(event->code == ABS_X) {
            device->raw_x = event->value;
            device->have_x = true;
        }
        else if(event->code == ABS_Y) {
            device->raw_y = event->value;
            device->have_y = true;
        }
    }
    else if(!device->multitouch &&
            event->type == EV_KEY &&
            event->code == BTN_TOUCH) {
        device->contact_down = event->value != 0;
    }

    if(event->type != EV_SYN || event->code != SYN_REPORT) {
        return GESTURE_ACTION_NONE;
    }

    if(device->gesture_blocked) {
        gesture_detector_cancel(detector);
        bool all_contacts_up =
            device->multitouch ? device->active_contacts == 0 : !device->contact_down;
        if(all_contacts_up) {
            device->gesture_blocked = false;
            device->tracked_slot = -1;
            device->have_x = false;
            device->have_y = false;
        }
        return GESTURE_ACTION_NONE;
    }

    if(!device->have_x || !device->have_y) {
        bool all_contacts_up =
            device->multitouch ? device->active_contacts == 0 : !device->contact_down;
        if(all_contacts_up) {
            device->tracked_slot = -1;
            gesture_detector_cancel(detector);
        }
        return GESTURE_ACTION_NONE;
    }

    int x = normalize_axis(device->raw_x, &device->x_axis);
    int y = normalize_axis(device->raw_y, &device->y_axis);
    rotate_coordinates(rotation, &x, &y);
    gesture_action_t action = gesture_detector_update(detector,
                                                      device->contact_down,
                                                      x,
                                                      y,
                                                      monotonic_ms());
    bool all_contacts_up =
        device->multitouch ? device->active_contacts == 0 : !device->contact_down;
    if(all_contacts_up) {
        device->tracked_slot = -1;
        device->have_x = false;
        device->have_y = false;
    }
    return action;
}

static void signal_handler(int signal_number)
{
    (void)signal_number;
    stop_requested = 1;
}

static bool parse_unsigned(const char * text, unsigned * value)
{
    char * end = NULL;
    errno = 0;
    unsigned long parsed = strtoul(text, &end, 10);
    if(errno != 0 || end == text || *end != 0 || parsed > 100000UL) return false;
    *value = (unsigned)parsed;
    return true;
}

static void print_usage(const char * program)
{
    printf("Usage: %s [options]", program);
    fputc(10, stdout);
    puts("  --device PATH                 evdev device; default scans automatically");
    puts("  --socket PATH                 launcher control socket");
    puts("  --rotation 0|90|180|270       touchscreen rotation");
    puts("  --edge-percent N              bottom start zone; default 20");
    puts("  --distance-percent N          upward distance; default 12");
    puts("  --max-horizontal-percent N    horizontal tolerance; default 45");
    puts("  --max-duration-ms N           maximum duration; default 2500");
    puts("  --verbose                     log recognized gestures");
    puts("  --help                        show this help");
}

static bool parse_arguments(int argc, char ** argv, settings_t * settings)
{
    gesture_detector_init(&settings->detector);
    settings->socket_path = "/run/lvgl-phone-launcher/control.sock";

    for(int i = 1; i < argc; i++) {
        if(strcmp(argv[i], "--device") == 0 && i + 1 < argc) {
            settings->device_path = argv[++i];
        }
        else if(strcmp(argv[i], "--socket") == 0 && i + 1 < argc) {
            settings->socket_path = argv[++i];
        }
        else if(strcmp(argv[i], "--rotation") == 0 && i + 1 < argc) {
            if(!parse_unsigned(argv[++i], &settings->rotation) ||
               (settings->rotation != 0 && settings->rotation != 90 &&
                settings->rotation != 180 && settings->rotation != 270)) {
                log_line("error", "rotation must be 0, 90, 180 or 270");
                return false;
            }
        }
        else if(strcmp(argv[i], "--edge-percent") == 0 && i + 1 < argc) {
            if(!parse_unsigned(argv[++i], &settings->detector.edge_percent) ||
               settings->detector.edge_percent == 0 ||
               settings->detector.edge_percent > 50) {
                log_line("error", "edge percent must be between 1 and 50");
                return false;
            }
        }
        else if(strcmp(argv[i], "--distance-percent") == 0 && i + 1 < argc) {
            if(!parse_unsigned(argv[++i], &settings->detector.distance_percent) ||
               settings->detector.distance_percent == 0 ||
               settings->detector.distance_percent > 100) {
                log_line("error", "distance percent must be between 1 and 100");
                return false;
            }
        }
        else if(strcmp(argv[i], "--max-horizontal-percent") == 0 && i + 1 < argc) {
            if(!parse_unsigned(argv[++i], &settings->detector.max_horizontal_percent) ||
               settings->detector.max_horizontal_percent > 100) {
                log_line("error", "horizontal percent must be between 0 and 100");
                return false;
            }
        }
        else if(strcmp(argv[i], "--max-duration-ms") == 0 && i + 1 < argc) {
            unsigned duration = 0;
            if(!parse_unsigned(argv[++i], &duration) || duration < 100) {
                log_line("error", "maximum duration must be at least 100 ms");
                return false;
            }
            settings->detector.max_duration_ms = duration;
        }
        else if(strcmp(argv[i], "--verbose") == 0) {
            settings->verbose = true;
        }
        else if(strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            exit(EXIT_SUCCESS);
        }
        else {
            fprintf(stderr, "lvgl-phone-gesture: unknown option: %s", argv[i]);
            fputc(10, stderr);
            return false;
        }
    }
    return true;
}

static int monitor_device(int input_fd,
                          touch_device_t * device,
                          settings_t * settings,
                          int control_fd)
{
    struct pollfd descriptor = {
        .fd = input_fd,
        .events = POLLIN
    };

    reset_contact(device, &settings->detector);
    fprintf(stderr, "lvgl-phone-gesture: monitoring %s (%s)",
            device->path, device->name);
    fputc(10, stderr);

    while(!stop_requested) {
        int poll_result = poll(&descriptor, 1, 1000);
        if(poll_result < 0) {
            if(errno == EINTR) continue;
            return -1;
        }
        if(poll_result == 0) continue;
        if((descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) return -1;

        struct input_event events[32];
        ssize_t size = read(input_fd, events, sizeof(events));
        if(size < 0) {
            if(errno == EAGAIN || errno == EINTR) continue;
            return -1;
        }
        if(size == 0) return -1;

        size_t count = (size_t)size / sizeof(events[0]);
        for(size_t i = 0; i < count; i++) {
            if(events[i].type == EV_SYN && events[i].code == SYN_DROPPED) {
                log_line("warning", "input events dropped; reopening touchscreen");
                return -1;
            }

            gesture_action_t action =
                process_event(device, &settings->detector, &events[i], settings->rotation);
            if(action == GESTURE_ACTION_HOME) {
                if(settings->verbose) log_line("info", "HOME gesture recognized");
                send_home_command(control_fd, settings->socket_path);
            }
        }
    }
    return 0;
}

int main(int argc, char ** argv)
{
    settings_t settings;
    memset(&settings, 0, sizeof(settings));
    if(!parse_arguments(argc, argv, &settings)) {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = signal_handler;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);

    int control_fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if(control_fd < 0) {
        fprintf(stderr, "lvgl-phone-gesture: cannot create control socket: %s",
                strerror(errno));
        fputc(10, stderr);
        return EXIT_FAILURE;
    }

    while(!stop_requested) {
        touch_device_t device;
        int input_fd = open_touch_device(settings.device_path, &device);
        if(input_fd < 0) {
            log_line("warning", "no supported touchscreen found; retrying");
            sleep(2);
            continue;
        }

        int result = monitor_device(input_fd, &device, &settings, control_fd);
        close(input_fd);
        if(result < 0 && !stop_requested) {
            log_line("warning", "touchscreen unavailable; rescanning");
            sleep(1);
        }
    }

    close(control_fd);
    return EXIT_SUCCESS;
}
