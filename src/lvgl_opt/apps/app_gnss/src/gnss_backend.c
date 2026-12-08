#include "gnss_backend.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_UART_DEVICE "/dev/ttyACM0"
#define LINE_BUFFER_SIZE 512
#define READ_BUFFER_SIZE 256
#define FIX_TIMEOUT_MS 120000U

static pthread_mutex_t backend_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker_thread;
static gnss_snapshot_t current_snapshot;
static int worker_started;
static int worker_running;
static int fix_requested;

static uint64_t monotonic_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000U + (uint64_t)now.tv_nsec / 1000000U;
}

static int is_enabled(const char * value)
{
    return value != NULL && value[0] != '\0' && strcmp(value, "0") != 0 &&
           strcmp(value, "false") != 0 && strcmp(value, "FALSE") != 0;
}

static int should_run(void)
{
    int running;
    pthread_mutex_lock(&backend_mutex);
    running = worker_running;
    pthread_mutex_unlock(&backend_mutex);
    return running;
}

static void set_state(gnss_state_t state, const char * format, ...)
{
    va_list arguments;

    pthread_mutex_lock(&backend_mutex);
    current_snapshot.state = state;
    va_start(arguments, format);
    vsnprintf(current_snapshot.message, sizeof(current_snapshot.message),
              format, arguments);
    va_end(arguments);
    pthread_mutex_unlock(&backend_mutex);
}

static int take_fix_request(void)
{
    int requested;
    pthread_mutex_lock(&backend_mutex);
    requested = fix_requested;
    fix_requested = 0;
    pthread_mutex_unlock(&backend_mutex);
    return requested;
}

static int sleep_interruptible(unsigned int duration_ms)
{
    unsigned int elapsed = 0;
    while(elapsed < duration_ms) {
        unsigned int slice = duration_ms - elapsed;
        if(slice > 100U) slice = 100U;
        if(!should_run()) return -1;
        usleep(slice * 1000U);
        elapsed += slice;
    }
    return 0;
}

static int open_uart(const char * device)
{
    struct termios tty;
    int fd = open(device, O_RDWR | O_NOCTTY | O_NONBLOCK);

    if(fd < 0) return -1;
    memset(&tty, 0, sizeof(tty));
    if(tcgetattr(fd, &tty) != 0) {
        close(fd);
        return -1;
    }

    cfsetispeed(&tty, B115200);
    cfsetospeed(&tty, B115200);
    tty.c_cflag &= ~(PARENB | CSTOPB | CSIZE);
    tty.c_cflag |= CS8 | CREAD | CLOCAL;
#ifdef CRTSCTS
    tty.c_cflag &= ~CRTSCTS;
#endif
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);
    tty.c_iflag &= ~(IXON | IXOFF | IXANY | ICRNL | INLCR | IGNCR);
    tty.c_oflag &= ~OPOST;
    tty.c_cc[VMIN] = 0;
    tty.c_cc[VTIME] = 0;

    tcflush(fd, TCIOFLUSH);
    if(tcsetattr(fd, TCSANOW, &tty) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void set_modem_lines(int fd)
{
    int status = 0;
    if(ioctl(fd, TIOCMGET, &status) == 0) {
        status |= TIOCM_DTR | TIOCM_RTS;
        (void)ioctl(fd, TIOCMSET, &status);
    }
}

static int write_all(int fd, const char * data)
{
    size_t length = strlen(data);
    size_t sent = 0;

    while(sent < length && should_run()) {
        ssize_t result = write(fd, data + sent, length - sent);
        if(result > 0) {
            sent += (size_t)result;
            continue;
        }
        if(result < 0 && errno == EINTR) continue;
        if(result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd output = {fd, POLLOUT, 0};
            if(poll(&output, 1, 250) >= 0) continue;
        }
        return -1;
    }

    return sent == length ? 0 : -1;
}

static int send_command(int fd, const char * command, unsigned int delay_ms)
{
    set_modem_lines(fd);
    if(write_all(fd, command) != 0) return -1;
    if(delay_ms > 0 && sleep_interruptible(delay_ms) != 0) return -1;
    return 0;
}

static int start_receiver(int fd)
{
    static const char * commands[] = {
        "AT#XGPS=0\r\n",
        "AT+CFUN=0\r\n",
        "AT%XSYSTEMMODE=0,0,1,0\r\n",
        "AT+CFUN=31\r\n",
        "AT#XGPS=1,0,0,0\r\n"
    };
    size_t index;

    tcflush(fd, TCIFLUSH);
    for(index = 0; index < sizeof(commands) / sizeof(commands[0]); ++index) {
        if(send_command(fd, commands[index], 2000U) != 0) return -1;
    }
    return 0;
}

static char * trim_token(char * token)
{
    char * end;
    while(*token == ' ' || *token == '\t' || *token == '"') token++;
    end = token + strlen(token);
    while(end > token &&
          (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' ||
           end[-1] == '\n' || end[-1] == '"')) {
        *--end = '\0';
    }
    return token;
}

static int parse_number(const char * text, double * value)
{
    char * end;
    double parsed;

    if(text == NULL || text[0] == '\0') return -1;
    errno = 0;
    parsed = strtod(text, &end);
    while(*end == ' ' || *end == '\t') end++;
    if(errno != 0 || end == text || *end != '\0' || !isfinite(parsed)) return -1;
    *value = parsed;
    return 0;
}

int gnss_backend_parse_xgps(const char * line, gnss_fix_t * fix)
{
    char buffer[LINE_BUFFER_SIZE];
    char * fields[7] = {0};
    char * payload;
    char * save_pointer = NULL;
    char * token;
    size_t index = 0;
    int length;

    if(line == NULL || fix == NULL || strlen(line) >= sizeof(buffer)) return -1;
    snprintf(buffer, sizeof(buffer), "%s", line);
    payload = strstr(buffer, "#XGPS:");
    if(payload == NULL) return -1;
    payload += strlen("#XGPS:");

    token = strtok_r(payload, ",", &save_pointer);
    while(token != NULL && index < 7) {
        fields[index++] = trim_token(token);
        token = strtok_r(NULL, ",", &save_pointer);
    }
    if(index != 7 || token != NULL) return -1;

    memset(fix, 0, sizeof(*fix));
    fix->accuracy_m = NAN;
    fix->heading_deg = NAN;
    if(parse_number(fields[0], &fix->latitude) != 0 ||
       parse_number(fields[1], &fix->longitude) != 0 ||
       parse_number(fields[2], &fix->altitude_m) != 0 ||
       parse_number(fields[4], &fix->speed_mps) != 0) {
        return -1;
    }
    (void)parse_number(fields[3], &fix->accuracy_m);
    (void)parse_number(fields[5], &fix->heading_deg);
    if(fix->latitude < -90.0 || fix->latitude > 90.0 ||
       fix->longitude < -180.0 || fix->longitude > 180.0) {
        return -1;
    }

    length = (int)strlen(fields[6]);
    if(length < 19) return -1;
    memcpy(fix->utc_date, fields[6], 10);
    fix->utc_date[10] = '\0';
    memcpy(fix->utc_time, fields[6] + 11, 8);
    fix->utc_time[8] = '\0';
    fix->valid = 1;
    return 0;
}

static void publish_fix(gnss_fix_t * fix, const char * message)
{
    pthread_mutex_lock(&backend_mutex);
    fix->sequence = current_snapshot.fix.sequence + 1U;
    current_snapshot.fix = *fix;
    current_snapshot.state = GNSS_STATE_FIXED;
    snprintf(current_snapshot.message, sizeof(current_snapshot.message), "%s", message);
    pthread_mutex_unlock(&backend_mutex);
}

static void make_demo_fix(gnss_fix_t * fix)
{
    struct tm utc;
    time_t now = time(NULL);

    memset(fix, 0, sizeof(*fix));
    fix->latitude = 22.543096;
    fix->longitude = 114.057865;
    fix->altitude_m = 18.4;
    fix->accuracy_m = 2.8;
    fix->speed_mps = 0.2;
    fix->heading_deg = 37.0;
    gmtime_r(&now, &utc);
    strftime(fix->utc_date, sizeof(fix->utc_date), "%Y-%m-%d", &utc);
    strftime(fix->utc_time, sizeof(fix->utc_time), "%H:%M:%S", &utc);
    fix->valid = 1;
}

static void process_line(char * line, int fd)
{
    gnss_fix_t fix;
    gnss_state_t state;

    pthread_mutex_lock(&backend_mutex);
    state = current_snapshot.state;
    pthread_mutex_unlock(&backend_mutex);
    if(state != GNSS_STATE_LOCATING) return;

    if(gnss_backend_parse_xgps(line, &fix) == 0) {
        publish_fix(&fix, "Fresh satellite fix");
        (void)send_command(fd, "AT#XGPS=0\r\n", 0);
    }
}

static void * worker_entry(void * parameter)
{
    char line[LINE_BUFFER_SIZE] = {0};
    char input[READ_BUFFER_SIZE];
    char device[sizeof(current_snapshot.device)];
    size_t line_length = 0;
    uint64_t locate_started = 0;
    int fd = -1;
    int demo_mode;
    (void)parameter;

    pthread_mutex_lock(&backend_mutex);
    snprintf(device, sizeof(device), "%s", current_snapshot.device);
    demo_mode = current_snapshot.demo_mode;
    pthread_mutex_unlock(&backend_mutex);

    if(demo_mode) {
        set_state(GNSS_STATE_IDLE, "Demo receiver ready");
    }
    else {
        fd = open_uart(device);
        if(fd >= 0) set_state(GNSS_STATE_IDLE, "Receiver ready");
        else set_state(GNSS_STATE_DISCONNECTED, "Receiver unavailable");
    }

    while(should_run()) {
        if(take_fix_request()) {
            if(demo_mode) {
                gnss_fix_t fix;
                if(sleep_interruptible(1400U) != 0) break;
                make_demo_fix(&fix);
                publish_fix(&fix, "Simulated satellite fix");
                continue;
            }

            if(fd < 0) fd = open_uart(device);
            if(fd < 0) {
                set_state(GNSS_STATE_ERROR, "Cannot open GNSS UART");
                continue;
            }
            if(start_receiver(fd) != 0) {
                close(fd);
                fd = -1;
                set_state(GNSS_STATE_ERROR, "GNSS command failed");
                continue;
            }
            locate_started = monotonic_ms();
            set_state(GNSS_STATE_LOCATING, "Searching for satellites");
        }

        if(fd >= 0) {
            struct pollfd input_poll = {fd, POLLIN, 0};
            int ready = poll(&input_poll, 1, 100);
            if(ready > 0 && (input_poll.revents & POLLIN)) {
                ssize_t count = read(fd, input, sizeof(input));
                ssize_t input_index;
                if(count == 0) {
                    close(fd);
                    fd = -1;
                    set_state(GNSS_STATE_ERROR, "GNSS UART disconnected");
                    continue;
                }
                if(count < 0 && errno != EINTR && errno != EAGAIN &&
                   errno != EWOULDBLOCK) {
                    close(fd);
                    fd = -1;
                    set_state(GNSS_STATE_ERROR, "GNSS UART read failed");
                    continue;
                }
                for(input_index = 0; input_index < count; ++input_index) {
                    char character = input[input_index];
                    if(character == '\r') continue;
                    if(character == '\n') {
                        line[line_length] = '\0';
                        if(line_length > 0) process_line(line, fd);
                        line_length = 0;
                        continue;
                    }
                    if(line_length + 1U < sizeof(line)) {
                        line[line_length++] = character;
                    }
                    else {
                        line_length = 0;
                    }
                }
            }
            else if(ready > 0 &&
                    (input_poll.revents & (POLLERR | POLLHUP | POLLNVAL))) {
                close(fd);
                fd = -1;
                set_state(GNSS_STATE_ERROR, "GNSS UART disconnected");
            }
            else if(ready < 0 && errno != EINTR) {
                close(fd);
                fd = -1;
                set_state(GNSS_STATE_ERROR, "GNSS UART read failed");
            }
        }
        else {
            usleep(100000U);
        }

        pthread_mutex_lock(&backend_mutex);
        if(current_snapshot.state == GNSS_STATE_LOCATING && locate_started != 0 &&
           monotonic_ms() - locate_started >= FIX_TIMEOUT_MS) {
            current_snapshot.state = GNSS_STATE_ERROR;
            snprintf(current_snapshot.message, sizeof(current_snapshot.message),
                     "Satellite fix timed out");
            locate_started = 0;
            pthread_mutex_unlock(&backend_mutex);
            if(fd >= 0) (void)send_command(fd, "AT#XGPS=0\r\n", 0);
        }
        else {
            pthread_mutex_unlock(&backend_mutex);
        }
    }

    if(fd >= 0) {
        (void)write_all(fd, "AT#XGPS=0\r\n");
        close(fd);
    }
    return NULL;
}

int gnss_backend_init(const char * device_path)
{
    const char * env_device = getenv("GNSS_UART_DEVICE");
    const char * selected_device = device_path;
    const char * demo = getenv("GNSS_DEMO");
    int result;

    if(worker_started) return 0;
    if(selected_device == NULL || selected_device[0] == '\0') {
        selected_device = (env_device != NULL && env_device[0] != '\0')
                              ? env_device
                              : DEFAULT_UART_DEVICE;
    }

    pthread_mutex_lock(&backend_mutex);
    memset(&current_snapshot, 0, sizeof(current_snapshot));
    snprintf(current_snapshot.device, sizeof(current_snapshot.device), "%s",
             selected_device);
    current_snapshot.state = GNSS_STATE_DISCONNECTED;
    current_snapshot.demo_mode = is_enabled(demo);
    snprintf(current_snapshot.message, sizeof(current_snapshot.message),
             "Starting receiver");
    worker_running = 1;
    fix_requested = 0;
    pthread_mutex_unlock(&backend_mutex);

    result = pthread_create(&worker_thread, NULL, worker_entry, NULL);
    if(result != 0) {
        pthread_mutex_lock(&backend_mutex);
        worker_running = 0;
        current_snapshot.state = GNSS_STATE_ERROR;
        snprintf(current_snapshot.message, sizeof(current_snapshot.message),
                 "Cannot start GNSS worker");
        pthread_mutex_unlock(&backend_mutex);
        return -1;
    }
    worker_started = 1;
    return 0;
}

void gnss_backend_deinit(void)
{
    if(!worker_started) return;

    pthread_mutex_lock(&backend_mutex);
    worker_running = 0;
    fix_requested = 0;
    pthread_mutex_unlock(&backend_mutex);
    pthread_join(worker_thread, NULL);
    worker_started = 0;
}

int gnss_backend_request_fix(void)
{
    int available;

    pthread_mutex_lock(&backend_mutex);
    available = worker_running;
    if(available && current_snapshot.state != GNSS_STATE_LOCATING &&
       !fix_requested) {
        fix_requested = 1;
        current_snapshot.state = GNSS_STATE_LOCATING;
        snprintf(current_snapshot.message, sizeof(current_snapshot.message),
                 "Preparing GNSS receiver");
    }
    pthread_mutex_unlock(&backend_mutex);
    return available ? 0 : -1;
}

void gnss_backend_get_snapshot(gnss_snapshot_t * snapshot)
{
    if(snapshot == NULL) return;
    pthread_mutex_lock(&backend_mutex);
    *snapshot = current_snapshot;
    pthread_mutex_unlock(&backend_mutex);
}
