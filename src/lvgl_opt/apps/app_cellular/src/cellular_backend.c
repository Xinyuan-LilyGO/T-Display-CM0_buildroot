#include "cellular_backend.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define DEFAULT_UART_DEVICE "/dev/ttyACM0"
#define RESPONSE_SIZE       1024
#define COMMAND_TIMEOUT_MS  1500

static void set_unknown(char * value, size_t size)
{
    snprintf(value, size, "--");
}

static void initialize_info(cellular_info_t * info)
{
    const char * configured_device = getenv("CELLULAR_UART_DEVICE");

    memset(info, 0, sizeof(*info));
    info->state = CELLULAR_STATE_ERROR;
    info->signal_percent = -1;
    info->signal_dbm = -999;
    snprintf(info->device, sizeof(info->device), "%s",
             configured_device && configured_device[0] ? configured_device : DEFAULT_UART_DEVICE);
    set_unknown(info->iccid, sizeof(info->iccid));
    set_unknown(info->imsi, sizeof(info->imsi));
    set_unknown(info->imei, sizeof(info->imei));
    set_unknown(info->firmware, sizeof(info->firmware));
    set_unknown(info->operator_name, sizeof(info->operator_name));
    set_unknown(info->registration, sizeof(info->registration));
    snprintf(info->message, sizeof(info->message), "Unable to read modem");
}

static int open_uart(const char * device)
{
    struct termios tty;
    int descriptor = open(device, O_RDWR | O_NOCTTY | O_NONBLOCK);

    if(descriptor < 0) return -1;
    memset(&tty, 0, sizeof(tty));
    if(tcgetattr(descriptor, &tty) != 0) {
        close(descriptor);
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

    if(tcsetattr(descriptor, TCSANOW, &tty) != 0) {
        close(descriptor);
        return -1;
    }
    tcflush(descriptor, TCIOFLUSH);
    return descriptor;
}

static int write_all(int descriptor, const char * data, size_t length)
{
    size_t written = 0;
    while(written < length) {
        ssize_t result = write(descriptor, data + written, length - written);
        if(result > 0) written += (size_t)result;
        else if(result < 0 && errno == EINTR) continue;
        else if(result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd output = {descriptor, POLLOUT, 0};
            if(poll(&output, 1, 200) <= 0) return -1;
        }
        else return -1;
    }
    return 0;
}

static int send_command(int descriptor, const char * command,
                        char * response, size_t response_size)
{
    struct pollfd input = {descriptor, POLLIN, 0};
    int elapsed = 0;
    size_t used = 0;

    response[0] = 0;
    tcflush(descriptor, TCIFLUSH);
    if(write_all(descriptor, command, strlen(command)) != 0) return -1;

    while(elapsed < COMMAND_TIMEOUT_MS && used + 1 < response_size) {
        int wait_ms = 100;
        int ready = poll(&input, 1, wait_ms);
        elapsed += wait_ms;
        if(ready < 0 && errno == EINTR) continue;
        if(ready < 0) return -1;
        if(ready == 0) continue;
        if(input.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
        if(input.revents & POLLIN) {
            ssize_t count = read(descriptor, response + used, response_size - used - 1);
            if(count > 0) {
                used += (size_t)count;
                response[used] = 0;
                if(strstr(response, "\r\nOK\r\n") || strstr(response, "\nOK\r\n") ||
                   strstr(response, "\r\nERROR\r\n") || strstr(response, "\nERROR\r\n"))
                    break;
            }
        }
    }
    return used > 0 ? (int)used : -1;
}

static char * trim(char * text)
{
    char * end;
    while(*text && isspace((unsigned char)*text)) text++;
    end = text + strlen(text);
    while(end > text && isspace((unsigned char)end[-1])) end--;
    *end = 0;
    return text;
}

static bool copy_prefixed_value(char * response, const char * prefix,
                                char * output, size_t output_size)
{
    char * position = strstr(response, prefix);
    char * end;
    char * value;
    if(position == NULL) return false;
    position += strlen(prefix);
    value = trim(position);
    end = strpbrk(value, "\r\n");
    if(end) *end = 0;
    value = trim(value);
    if(value[0] == 0) return false;
    snprintf(output, output_size, "%s", value);
    return true;
}

static bool copy_digit_line(char * response, int minimum_digits,
                            char * output, size_t output_size)
{
    char * save = NULL;
    char * line = strtok_r(response, "\r\n", &save);
    while(line) {
        char * value = trim(line);
        size_t index;
        size_t length = strlen(value);
        bool digits = length >= (size_t)minimum_digits;
        for(index = 0; digits && index < length; index++)
            digits = isdigit((unsigned char)value[index]) != 0;
        if(digits) {
            snprintf(output, output_size, "%s", value);
            return true;
        }
        line = strtok_r(NULL, "\r\n", &save);
    }
    return false;
}

static bool copy_first_data_line(char * response, const char * command,
                                 char * output, size_t output_size)
{
    char * save = NULL;
    char * line = strtok_r(response, "\r\n", &save);
    while(line) {
        char * value = trim(line);
        if(value[0] && strcmp(value, command) != 0 && strcmp(value, "OK") != 0 &&
           strcmp(value, "ERROR") != 0) {
            snprintf(output, output_size, "%s", value);
            return true;
        }
        line = strtok_r(NULL, "\r\n", &save);
    }
    return false;
}

typedef enum {
    SIM_PROBE_READY,
    SIM_PROBE_ABSENT,
    SIM_PROBE_LOCKED,
    SIM_PROBE_ERROR
} sim_probe_result_t;

static sim_probe_result_t probe_sim(int descriptor)
{
    char response[RESPONSE_SIZE];
    if(send_command(descriptor, "AT+CPIN?\r\n", response, sizeof(response)) < 0)
        return SIM_PROBE_ERROR;
    if(strstr(response, "+CPIN: READY")) return SIM_PROBE_READY;
    if(strstr(response, "SIM PIN") || strstr(response, "SIM PUK") ||
       strstr(response, "PH-SIM"))
        return SIM_PROBE_LOCKED;
    if(strstr(response, "NOT INSERTED") || strstr(response, "not inserted") ||
       strstr(response, "SIM FAILURE") || strstr(response, "+CME ERROR: 10"))
        return SIM_PROBE_ABSENT;
    return SIM_PROBE_ERROR;
}

static bool read_iccid(int descriptor, cellular_info_t * info)
{
    char response[RESPONSE_SIZE];
    if(send_command(descriptor, "AT%XICCID\r\n", response, sizeof(response)) > 0 &&
       (copy_prefixed_value(response, "%XICCID:", info->iccid, sizeof(info->iccid)) ||
        copy_prefixed_value(response, "XICCID:", info->iccid, sizeof(info->iccid))))
        return true;
    if(send_command(descriptor, "AT+CCID\r\n", response, sizeof(response)) > 0 &&
       (copy_prefixed_value(response, "+CCID:", info->iccid, sizeof(info->iccid)) ||
        copy_digit_line(response, 18, info->iccid, sizeof(info->iccid))))
        return true;
    set_unknown(info->iccid, sizeof(info->iccid));
    return false;
}

static bool read_digit_value(int descriptor, const char * command, const char * prefix,
                             int minimum_digits, char * output, size_t output_size)
{
    char response[RESPONSE_SIZE];
    if(send_command(descriptor, command, response, sizeof(response)) <= 0) {
        set_unknown(output, output_size);
        return false;
    }
    if(prefix && copy_prefixed_value(response, prefix, output, output_size)) return true;
    if(copy_digit_line(response, minimum_digits, output, output_size)) return true;
    set_unknown(output, output_size);
    return false;
}

static void read_firmware(int descriptor, cellular_info_t * info)
{
    char response[RESPONSE_SIZE];
    if(send_command(descriptor, "AT+CGMR\r\n", response, sizeof(response)) <= 0 ||
       !copy_first_data_line(response, "AT+CGMR", info->firmware, sizeof(info->firmware)))
        set_unknown(info->firmware, sizeof(info->firmware));
}

static void read_operator(int descriptor, cellular_info_t * info)
{
    char response[RESPONSE_SIZE];
    char * start;
    char * end;
    if(send_command(descriptor, "AT+COPS?\r\n", response, sizeof(response)) <= 0) return;
    start = strstr(response, "+COPS:");
    if(!start) return;
    start = strchr(start, '"');
    if(!start) return;
    start++;
    end = strchr(start, '"');
    if(!end) return;
    *end = 0;
    snprintf(info->operator_name, sizeof(info->operator_name), "%s", start);
}

static void read_registration(int descriptor, cellular_info_t * info)
{
    char response[RESPONSE_SIZE];
    char * position;
    int mode = 0;
    int status = -1;
    if(send_command(descriptor, "AT+CEREG?\r\n", response, sizeof(response)) <= 0) return;
    position = strstr(response, "+CEREG:");
    if(position && sscanf(position, "+CEREG: %d,%d", &mode, &status) == 2) {
        const char * labels[] = {
            "Not registered", "Home network", "Searching", "Registration denied",
            "Unknown", "Roaming"
        };
        snprintf(info->registration, sizeof(info->registration), "%s",
                 status >= 0 && status <= 5 ? labels[status] : "Unknown");
    }
}

static void read_signal(int descriptor, cellular_info_t * info)
{
    char response[RESPONSE_SIZE];
    char * position;
    int rssi = 99;
    int ber = 99;
    if(send_command(descriptor, "AT+CSQ\r\n", response, sizeof(response)) <= 0) return;
    position = strstr(response, "+CSQ:");
    if(position && sscanf(position, "+CSQ: %d,%d", &rssi, &ber) == 2 && rssi >= 0 && rssi <= 31) {
        info->signal_percent = (rssi * 100 + 15) / 31;
        info->signal_dbm = -113 + (2 * rssi);
    }
}

static void read_modem(cellular_info_t * info)
{
    char response[RESPONSE_SIZE];
    int descriptor;
    sim_probe_result_t sim_probe;
    bool iccid_read;
    bool imsi_read;

    initialize_info(info);
    descriptor = open_uart(info->device);
    if(descriptor < 0) {
        info->state = CELLULAR_STATE_NO_MODEM;
        snprintf(info->message, sizeof(info->message), "Modem not found");
        return;
    }

    if(send_command(descriptor, "AT\r\n", response, sizeof(response)) <= 0 ||
       strstr(response, "OK") == NULL) {
        close(descriptor);
        snprintf(info->message, sizeof(info->message), "Modem is not responding");
        return;
    }
    info->modem_present = true;

    sim_probe = probe_sim(descriptor);
    if(sim_probe != SIM_PROBE_READY) {
        if(sim_probe == SIM_PROBE_ABSENT) {
            info->state = CELLULAR_STATE_NO_SIM;
            snprintf(info->message, sizeof(info->message), "SIM card not inserted");
        }
        else if(sim_probe == SIM_PROBE_LOCKED) {
            info->state = CELLULAR_STATE_SIM_LOCKED;
            snprintf(info->message, sizeof(info->message), "SIM PIN or PUK required");
        }
        else {
            info->state = CELLULAR_STATE_ERROR;
            snprintf(info->message, sizeof(info->message), "Unable to read SIM status");
        }
        close(descriptor);
        return;
    }
    info->sim_present = true;

    iccid_read = read_iccid(descriptor, info);
    imsi_read = read_digit_value(descriptor, "AT+CIMI\r\n", NULL, 14,
                                 info->imsi, sizeof(info->imsi));
    read_digit_value(descriptor, "AT+CGSN\r\n", "+CGSN:", 14,
                     info->imei, sizeof(info->imei));
    read_firmware(descriptor, info);
    read_operator(descriptor, info);
    read_registration(descriptor, info);
    read_signal(descriptor, info);
    close(descriptor);

    if(!iccid_read && !imsi_read) {
        info->state = CELLULAR_STATE_ERROR;
        snprintf(info->message, sizeof(info->message), "SIM identifiers unavailable");
    }
    else if(!iccid_read || !imsi_read) {
        info->state = CELLULAR_STATE_READY;
        snprintf(info->message, sizeof(info->message), "SIM card read partially");
    }
    else {
        info->state = CELLULAR_STATE_READY;
        snprintf(info->message, sizeof(info->message), "SIM card read successfully");
    }
}

static void * worker_entry(void * context)
{
    cellular_backend_t * backend = context;
    while(true) {
        cellular_info_t result;
        pthread_mutex_lock(&backend->mutex);
        while(backend->running && !backend->request_pending)
            pthread_cond_wait(&backend->condition, &backend->mutex);
        if(!backend->running) {
            pthread_mutex_unlock(&backend->mutex);
            break;
        }
        backend->request_pending = false;
        pthread_mutex_unlock(&backend->mutex);

        read_modem(&result);

        pthread_mutex_lock(&backend->mutex);
        backend->result = result;
        backend->result_pending = true;
        pthread_mutex_unlock(&backend->mutex);
    }
    return NULL;
}

int cellular_backend_init(cellular_backend_t * backend)
{
    if(!backend) return -1;
    memset(backend, 0, sizeof(*backend));
    if(pthread_mutex_init(&backend->mutex, NULL) != 0) return -1;
    if(pthread_cond_init(&backend->condition, NULL) != 0) {
        pthread_mutex_destroy(&backend->mutex);
        return -1;
    }
    backend->running = true;
    if(pthread_create(&backend->thread, NULL, worker_entry, backend) != 0) {
        backend->running = false;
        pthread_cond_destroy(&backend->condition);
        pthread_mutex_destroy(&backend->mutex);
        return -1;
    }
    return 0;
}

void cellular_backend_deinit(cellular_backend_t * backend)
{
    if(!backend || !backend->running) return;
    pthread_mutex_lock(&backend->mutex);
    backend->running = false;
    pthread_cond_signal(&backend->condition);
    pthread_mutex_unlock(&backend->mutex);
    pthread_join(backend->thread, NULL);
    pthread_cond_destroy(&backend->condition);
    pthread_mutex_destroy(&backend->mutex);
}

bool cellular_backend_request(cellular_backend_t * backend)
{
    bool accepted = false;
    if(!backend) return false;
    pthread_mutex_lock(&backend->mutex);
    if(backend->running && !backend->request_pending) {
        backend->request_pending = true;
        pthread_cond_signal(&backend->condition);
        accepted = true;
    }
    pthread_mutex_unlock(&backend->mutex);
    return accepted;
}

bool cellular_backend_poll(cellular_backend_t * backend, cellular_info_t * info)
{
    bool available = false;
    if(!backend || !info) return false;
    pthread_mutex_lock(&backend->mutex);
    if(backend->result_pending) {
        *info = backend->result;
        backend->result_pending = false;
        available = true;
    }
    pthread_mutex_unlock(&backend->mutex);
    return available;
}
