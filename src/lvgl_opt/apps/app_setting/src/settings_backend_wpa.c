#include "settings_backend.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define COMMAND_OUTPUT_SIZE 8192
#define COMMAND_TIMEOUT_MS 20000
#define BT_POWER_TIMEOUT_MS 6000
#define BT_SCAN_TIMEOUT_MS 8000
#define BT_DISCOVERY_MS 4000
#define SHUTDOWN_TIMEOUT_MS 5000
#define ROTATION_TIMEOUT_MS 5000

/* Each worker owns its deadline; cancellation is shared under the backend lock. */
static __thread settings_backend_t * command_backend;
static __thread int64_t operation_deadline;

static int64_t monotonic_milliseconds(void)
{
    struct timespec time_value;
    if(clock_gettime(CLOCK_MONOTONIC, &time_value) != 0) return 0;
    return (int64_t)time_value.tv_sec * 1000 + time_value.tv_nsec / 1000000;
}

static bool operation_cancelled(void)
{
    if(command_backend == NULL) return false;
    pthread_mutex_lock(&command_backend->lock);
    bool cancelled = command_backend->cancel_requested;
    pthread_mutex_unlock(&command_backend->lock);
    return cancelled;
}

static bool operation_expired(void)
{
    return operation_deadline > 0 &&
           monotonic_milliseconds() >= operation_deadline;
}

static bool operation_stopped(void)
{
    return operation_cancelled() || operation_expired();
}

static void drain_command_output(int descriptor, char * output, size_t output_size,
                                 size_t * used)
{
    char buffer[512];
    for(int reads = 0; reads < 64; reads++) {
        ssize_t count = read(descriptor, buffer, sizeof(buffer));
        if(count > 0) {
            if(output_size > 0 && *used < output_size - 1) {
                size_t available = output_size - 1 - *used;
                size_t copy_size = (size_t)count < available ? (size_t)count : available;
                memcpy(output + *used, buffer, copy_size);
                *used += copy_size;
                output[*used] = '\0';
            }
            continue;
        }
        if(count < 0 && errno == EINTR) continue;
        break;
    }
}

static void stop_command(pid_t pid, int * status)
{
    kill(-pid, SIGTERM);
    for(int attempt = 0; attempt < 10; attempt++) {
        pid_t result = waitpid(pid, status, WNOHANG);
        if(result == pid || (result < 0 && errno == ECHILD)) {
            kill(-pid, SIGKILL);
            return;
        }
        usleep(20 * 1000);
    }
    kill(-pid, SIGKILL);
    while(waitpid(pid, status, 0) < 0 && errno == EINTR) {}
}

static void append_timeout_message(char * output, size_t output_size, const char * command)
{
    if(output_size == 0) return;
    size_t used = strlen(output);
    snprintf(output + used, output_size - used, "%sCommand timed out: %s",
             used > 0 && output[used - 1] != '\n' ? "\n" : "", command);
}

static int run_command(char *const argv[], char * output, size_t output_size)
{
    if(output_size > 0) output[0] = '\0';
    if(operation_cancelled()) {
        snprintf(output, output_size, "Scan stopped");
        return 125;
    }
    if(operation_expired()) {
        append_timeout_message(output, output_size, argv[0]);
        return 124;
    }
    int64_t deadline = monotonic_milliseconds() + COMMAND_TIMEOUT_MS;
    if(operation_deadline > 0 && operation_deadline < deadline)
        deadline = operation_deadline;
    if(operation_deadline > 0 && strcmp(argv[0], "busctl") == 0) {
        int64_t query_deadline = monotonic_milliseconds() + 1000;
        if(query_deadline < deadline) deadline = query_deadline;
    }
    int pipe_fd[2];
    if(pipe(pipe_fd) != 0) {
        snprintf(output, output_size, "pipe: %s", strerror(errno));
        return -1;
    }

    pid_t pid = fork();
    if(pid < 0) {
        close(pipe_fd[0]);
        close(pipe_fd[1]);
        snprintf(output, output_size, "fork: %s", strerror(errno));
        return -1;
    }

    if(pid == 0) {
        if(setpgid(0, 0) != 0) _exit(126);
        close(pipe_fd[0]);
        dup2(pipe_fd[1], STDOUT_FILENO);
        dup2(pipe_fd[1], STDERR_FILENO);
        close(pipe_fd[1]);
        execvp(argv[0], argv);
        dprintf(STDERR_FILENO, "%s is unavailable\n", argv[0]);
        _exit(127);
    }

    setpgid(pid, pid);
    close(pipe_fd[1]);
    int flags = fcntl(pipe_fd[0], F_GETFL, 0);
    if(flags < 0 || fcntl(pipe_fd[0], F_SETFL, flags | O_NONBLOCK) < 0) {
        int saved_errno = errno;
        close(pipe_fd[0]);
        int status = 0;
        stop_command(pid, &status);
        snprintf(output, output_size, "fcntl: %s", strerror(saved_errno));
        return -1;
    }

    size_t used = 0;
    bool child_done = false;
    bool timed_out = false;
    bool cancelled = false;
    int status = 0;

    while(!child_done) {
        if(operation_cancelled()) {
            cancelled = true;
            stop_command(pid, &status);
            child_done = true;
            break;
        }
        drain_command_output(pipe_fd[0], output, output_size, &used);

        pid_t wait_result = waitpid(pid, &status, WNOHANG);
        if(wait_result == pid || (wait_result < 0 && errno == ECHILD)) {
            child_done = true;
            drain_command_output(pipe_fd[0], output, output_size, &used);
            break;
        }
        if(wait_result < 0 && errno != EINTR) break;

        int64_t remaining = deadline - monotonic_milliseconds();
        if(remaining <= 0) {
            timed_out = true;
            stop_command(pid, &status);
            child_done = true;
            drain_command_output(pipe_fd[0], output, output_size, &used);
            break;
        }

        struct pollfd poll_descriptor = {
            .fd = pipe_fd[0],
            .events = POLLIN | POLLHUP,
            .revents = 0
        };
        int poll_timeout = remaining > 100 ? 100 : (int)remaining;
        if(poll(&poll_descriptor, 1, poll_timeout) < 0 && errno != EINTR) break;
    }
    close(pipe_fd[0]);

    if(cancelled) {
        snprintf(output, output_size, "Scan stopped");
        return 125;
    }
    if(timed_out) {
        append_timeout_message(output, output_size, argv[0]);
        return 124;
    }
    if(!child_done) {
        stop_command(pid, &status);
        return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void copy_last_line(char * destination, size_t size, const char * source)
{
    if(source == NULL || source[0] == '\0') {
        snprintf(destination, size, "Operation failed. Check system services.");
        return;
    }
    const char * end = source + strlen(source);
    while(end > source && (end[-1] == '\n' || end[-1] == '\r')) end--;
    const char * start = end;
    while(start > source && start[-1] != '\n' && start[-1] != '\r') start--;
    size_t length = (size_t)(end - start);
    if(length >= size) length = size - 1;
    memcpy(destination, start, length);
    destination[length] = '\0';
}

static bool output_has(const char * output, const char * text)
{
    return output != NULL && strstr(output, text) != NULL;
}

static bool wpa_cli_available(void)
{
    char output[256];
    char *const command[] = { "wpa_cli", "-v", NULL };
    return run_command(command, output, sizeof(output)) == 0;
}

static void find_wifi_interface(char * interface_name, size_t size)
{
    const char * configured = getenv("WIFI_INTERFACE");
    if(configured != NULL && configured[0] != '\0') {
        snprintf(interface_name, size, "%s", configured);
        return;
    }

    DIR * directory = opendir("/sys/class/net");
    if(directory != NULL) {
        struct dirent * entry;
        while((entry = readdir(directory)) != NULL) {
            if(strncmp(entry->d_name, "wlan", 4) == 0 ||
               strncmp(entry->d_name, "wlp", 3) == 0 ||
               strncmp(entry->d_name, "wlx", 3) == 0) {
                snprintf(interface_name, size, "%s", entry->d_name);
                closedir(directory);
                return;
            }
        }
        closedir(directory);
    }
    snprintf(interface_name, size, "wlan0");
}

static bool interface_is_up(const char * interface_name)
{
    int descriptor = socket(AF_INET, SOCK_DGRAM, 0);
    if(descriptor < 0) return false;
    struct ifreq request;
    memset(&request, 0, sizeof(request));
    snprintf(request.ifr_name, sizeof(request.ifr_name), "%s", interface_name);
    bool is_up = ioctl(descriptor, SIOCGIFFLAGS, &request) == 0 &&
                 (request.ifr_flags & IFF_UP) != 0;
    close(descriptor);
    return is_up;
}

static bool interface_has_ipv4(const char * interface_name)
{
    int descriptor = socket(AF_INET, SOCK_DGRAM, 0);
    if(descriptor < 0) return false;
    struct ifreq request;
    memset(&request, 0, sizeof(request));
    snprintf(request.ifr_name, sizeof(request.ifr_name), "%s", interface_name);
    bool has_address = ioctl(descriptor, SIOCGIFADDR, &request) == 0;
    if(has_address) {
        const struct sockaddr_in * address =
            (const struct sockaddr_in *)&request.ifr_addr;
        has_address = address->sin_addr.s_addr != INADDR_ANY;
    }
    close(descriptor);
    return has_address;
}

static bool clear_wifi_ipv4(const char * interface_name,
                            char * output, size_t output_size)
{
    char * ip_command[] = {
        "ip", "-4", "addr", "flush", "dev", (char *)interface_name, NULL
    };
    if(run_command(ip_command, output, output_size) == 0 &&
       !interface_has_ipv4(interface_name))
        return true;

    char * ifconfig_command[] = {
        "ifconfig", (char *)interface_name, "0.0.0.0", NULL
    };
    return run_command(ifconfig_command, output, output_size) == 0 &&
           !interface_has_ipv4(interface_name);
}

static bool acquire_wifi_ipv4(const char * interface_name,
                              char * output, size_t output_size)
{
    char * command[] = {
        "udhcpc", "-i", (char *)interface_name,
        "-n", "-q", "-t", "5", "-T", "2", NULL
    };
    run_command(command, output, output_size);

    for(int attempt = 0; attempt < 10; attempt++) {
        if(interface_has_ipv4(interface_name)) return true;
        usleep(200 * 1000);
    }
    return false;
}

static bool query_wpa_power(char * output, size_t size)
{
    char interface_name[32];
    find_wifi_interface(interface_name, sizeof(interface_name));
    if(size > 0) output[0] = '\0';
    return interface_is_up(interface_name);
}

static bool query_nmcli_power(char * output, size_t size)
{
    char *const command[] = { "nmcli", "radio", "wifi", NULL };
    return run_command(command, output, size) == 0 && output_has(output, "enabled");
}

static bool query_wifi_power(char * output, size_t size)
{
    return wpa_cli_available() ? query_wpa_power(output, size)
                               : query_nmcli_power(output, size);
}

static bool set_wpa_power(bool enabled, char * output, size_t size)
{
    char interface_name[32];
    find_wifi_interface(interface_name, sizeof(interface_name));
    if(size > 0) output[0] = '\0';
    char * ip_command[] = { "ip", "link", "set", "dev", interface_name,
                            enabled ? "up" : "down", NULL };
    int status = run_command(ip_command, output, size);
    if(status != 0) {
        char * ifconfig_command[] = { "ifconfig", interface_name,
                                      enabled ? "up" : "down", NULL };
        status = run_command(ifconfig_command, output, size);
    }
    if(status != 0) return false;

    if(enabled) {
        char wpa_output[256];
        char *const ping[] = { "wpa_cli", "-i", interface_name, "ping", NULL };
        bool supplicant_ready = run_command(ping, wpa_output, sizeof(wpa_output)) == 0 &&
                                output_has(wpa_output, "PONG");
        if(!supplicant_ready) return interface_is_up(interface_name);

        char *const reconfigure[] = { "wpa_cli", "-i", interface_name,
                                      "reconfigure", NULL };
        run_command(reconfigure, wpa_output, sizeof(wpa_output));
    }
    return interface_is_up(interface_name) == enabled;
}

static bool find_bluetooth_interface(char * interface_name, size_t size)
{
    const char * configured = getenv("BLUETOOTH_INTERFACE");
    if(configured != NULL && configured[0] != '\0') {
        snprintf(interface_name, size, "%s", configured);
        return true;
    }

    DIR * directory = opendir("/sys/class/bluetooth");
    if(directory == NULL) return false;
    struct dirent * entry;
    while((entry = readdir(directory)) != NULL) {
        if(strncmp(entry->d_name, "hci", 3) == 0 && entry->d_name[3] != '\0') {
            snprintf(interface_name, size, "%s", entry->d_name);
            closedir(directory);
            return true;
        }
    }
    closedir(directory);
    return false;
}

static bool query_bluetooth_dbus_power_state(bool * powered, char * output,
                                             size_t size)
{
    char interface_name[32];
    if(!find_bluetooth_interface(interface_name, sizeof(interface_name))) {
        snprintf(output, size, "No Bluetooth controller found");
        return false;
    }

    char object_path[64];
    snprintf(object_path, sizeof(object_path), "/org/bluez/%s", interface_name);
    char * dbus_query[] = {
        "busctl", "--system", "get-property",
        "org.bluez", object_path, "org.bluez.Adapter1", "Powered", NULL
    };
    if(run_command(dbus_query, output, size) != 0) return false;
    if(output_has(output, "b true")) {
        *powered = true;
        return true;
    }
    if(output_has(output, "b false")) {
        *powered = false;
        return true;
    }
    return false;
}

static bool query_bluetooth_power_state(bool * powered, char * output, size_t size)
{
    if(query_bluetooth_dbus_power_state(powered, output, size)) return true;
    if(operation_stopped()) return false;
    char dbus_error[1024];
    snprintf(dbus_error, sizeof(dbus_error), "%s", output);

    char *const command[] = { "bluetoothctl", "--timeout", "5", "show", NULL };
    if(run_command(command, output, size) == 0) {
        if(output_has(output, "Powered: yes")) {
            *powered = true;
            return true;
        }
        if(output_has(output, "Powered: no")) {
            *powered = false;
            return true;
        }
    }

    if(dbus_error[0] != '\0') snprintf(output, size, "%s", dbus_error);
    return false;
}

static bool wait_for_bluez_adapter(bool * powered, char * output, size_t size,
                                   int attempts)
{
    for(int attempt = 0; attempt < attempts; attempt++) {
        if(operation_stopped()) return false;
        if(query_bluetooth_dbus_power_state(powered, output, size)) return true;
        usleep(200 * 1000);
    }
    return false;
}

static bool prepare_bluetooth_adapter(bool * powered, char * output, size_t size)
{
    if(query_bluetooth_dbus_power_state(powered, output, size)) return true;
    if(operation_stopped()) return false;
    char service_output[COMMAND_OUTPUT_SIZE];
    char * start[] = { "systemctl", "start", "bluetooth.service", NULL };
    int service_status = run_command(start, service_output, sizeof(service_output));
    if(wait_for_bluez_adapter(powered, output, size, 5)) return true;
    if(service_status != 0 && service_output[0] != '\0')
        snprintf(output, size, "%s", service_output);
    return false;
}

static bool query_bluetooth_power(char * output, size_t size)
{
    bool powered = false;
    return query_bluetooth_power_state(&powered, output, size) && powered;
}

static bool wait_for_bluetooth_power(bool expected, bool * powered,
                                     char * output, size_t size)
{
    for(int attempt = 0; attempt < 8; attempt++) {
        if(operation_stopped()) return false;
        if(attempt > 0) usleep(250 * 1000);
        if(query_bluetooth_dbus_power_state(powered, output, size) &&
           *powered == expected)
            return true;
    }
    return false;
}

static bool set_bluetooth_dbus_power(bool enabled, char * output, size_t size)
{
    char interface_name[32];
    if(!find_bluetooth_interface(interface_name, sizeof(interface_name))) {
        snprintf(output, size, "No Bluetooth controller found");
        return false;
    }

    char object_path[64];
    snprintf(object_path, sizeof(object_path), "/org/bluez/%s", interface_name);
    char * command[] = {
        "busctl", "--system", "set-property", "org.bluez", object_path,
        "org.bluez.Adapter1", "Powered", "b", enabled ? "true" : "false", NULL
    };
    return run_command(command, output, size) == 0;
}

static int signal_percent_from_dbm(int dbm)
{
    int percent = (dbm + 100) * 2;
    if(percent < 0) percent = 0;
    if(percent > 100) percent = 100;
    return percent;
}

static settings_wifi_security_t classify_wifi_security(const char * flags)
{
    if(flags == NULL || flags[0] == '\0' || strcmp(flags, "--") == 0)
        return SETTINGS_WIFI_SECURITY_OPEN;
    if(strstr(flags, "EAP") != NULL || strstr(flags, "802.1X") != NULL ||
       strstr(flags, "8021X") != NULL)
        return SETTINGS_WIFI_SECURITY_ENTERPRISE;
    if(strstr(flags, "OWE") != NULL)
        return SETTINGS_WIFI_SECURITY_OWE;
    if(strstr(flags, "WEP") != NULL)
        return SETTINGS_WIFI_SECURITY_WEP;

    bool has_sae = strstr(flags, "SAE") != NULL;
    bool has_psk = strstr(flags, "PSK") != NULL;
    if(has_sae && has_psk) return SETTINGS_WIFI_SECURITY_WPA_PSK_SAE;
    if(has_sae) return SETTINGS_WIFI_SECURITY_WPA_SAE;
    if(has_psk) return SETTINGS_WIFI_SECURITY_WPA_PSK;

    if(strstr(flags, "WPA") != NULL || strstr(flags, "RSN") != NULL ||
       strstr(flags, "PRIVACY") != NULL)
        return SETTINGS_WIFI_SECURITY_UNKNOWN;
    return SETTINGS_WIFI_SECURITY_OPEN;
}

static settings_wifi_security_t classify_nmcli_security(const char * security)
{
    if(security == NULL || security[0] == '\0' || strcmp(security, "--") == 0)
        return SETTINGS_WIFI_SECURITY_OPEN;
    if(strstr(security, "EAP") != NULL || strstr(security, "802.1X") != NULL ||
       strstr(security, "8021X") != NULL)
        return SETTINGS_WIFI_SECURITY_ENTERPRISE;
    if(strstr(security, "OWE") != NULL)
        return SETTINGS_WIFI_SECURITY_OWE;
    if(strstr(security, "WEP") != NULL)
        return SETTINGS_WIFI_SECURITY_WEP;

    bool has_sae = strstr(security, "SAE") != NULL ||
                   strstr(security, "WPA3") != NULL;
    bool has_psk = strstr(security, "PSK") != NULL ||
                   strstr(security, "WPA1") != NULL ||
                   strstr(security, "WPA2") != NULL;
    if(has_sae && has_psk) return SETTINGS_WIFI_SECURITY_WPA_PSK_SAE;
    if(has_sae) return SETTINGS_WIFI_SECURITY_WPA_SAE;
    if(has_psk) return SETTINGS_WIFI_SECURITY_WPA_PSK;
    return classify_wifi_security(security);
}

static void add_wifi_network(settings_backend_result_t * result, const char * ssid,
                             int signal, settings_wifi_security_t security,
                             bool connected)
{
    if(ssid == NULL || ssid[0] == '\0') return;
    for(int i = 0; i < result->wifi_count; i++) {
        if(strcmp(result->wifi[i].ssid, ssid) == 0) {
            if(signal > result->wifi[i].signal) result->wifi[i].signal = signal;
            if(result->wifi[i].security == SETTINGS_WIFI_SECURITY_UNKNOWN)
                result->wifi[i].security = security;
            if(connected) result->wifi[i].connected = true;
            return;
        }
    }
    if(result->wifi_count >= SETTINGS_MAX_WIFI_NETWORKS) return;
    settings_wifi_network_t * network = &result->wifi[result->wifi_count++];
    snprintf(network->ssid, sizeof(network->ssid), "%s", ssid);
    network->signal = signal;
    network->security = security;
    network->connected = connected;
}

static void get_wpa_connected_ssid(const char * interface_name,
                                   char * ssid, size_t ssid_size)
{
    char output[COMMAND_OUTPUT_SIZE];
    char * command[] = { "wpa_cli", "-i", (char *)interface_name, "status", NULL };
    ssid[0] = '\0';
    if(run_command(command, output, sizeof(output)) != 0) return;
    char status_ssid[96] = "";
    bool completed = false;
    char * line_save = NULL;
    for(char * line = strtok_r(output, "\r\n", &line_save); line != NULL;
        line = strtok_r(NULL, "\r\n", &line_save)) {
        if(strncmp(line, "ssid=", 5) == 0) {
            snprintf(status_ssid, sizeof(status_ssid), "%s", line + 5);
        }
        else if(strcmp(line, "wpa_state=COMPLETED") == 0) completed = true;
    }
    if(completed && status_ssid[0] != '\0')
        snprintf(ssid, ssid_size, "%s", status_ssid);
}

static int count_wpa_scan_rows(const char * output)
{
    int count = 0;
    const char * line = output;
    while(*line != '\0') {
        const char * end = strpbrk(line, "\r\n");
        if(end == NULL) end = line + strlen(line);
        const char * tab = memchr(line, '\t', (size_t)(end - line));
        if(tab != NULL && memchr(line, ':', (size_t)(tab - line)) != NULL)
            count++;
        line = end;
        while(*line == '\r' || *line == '\n') line++;
    }
    return count;
}

static void scan_wifi_wpa(settings_backend_result_t * result)
{
    char interface_name[32];
    find_wifi_interface(interface_name, sizeof(interface_name));
    char output[COMMAND_OUTPUT_SIZE];
    char * scan[] = { "wpa_cli", "-i", interface_name, "scan", NULL };
    int scan_status = run_command(scan, output, sizeof(output));
    bool scan_busy = output_has(output, "FAIL-BUSY");
    if(!scan_busy && (scan_status != 0 || !output_has(output, "OK"))) {
        result->success = false;
        copy_last_line(result->message, sizeof(result->message), output);
        return;
    }

    char * results[] = { "wpa_cli", "-i", interface_name, "scan_results", NULL };
    char latest_results[COMMAND_OUTPUT_SIZE];
    latest_results[0] = '\0';
    bool results_ready = false;
    int previous_count = -1;
    int stable_polls = 0;
    for(int attempt = 0; attempt < 20; attempt++) {
        usleep(400 * 1000);
        if(run_command(results, output, sizeof(output)) == 0) {
            results_ready = true;
            snprintf(latest_results, sizeof(latest_results), "%s", output);
            int network_count = count_wpa_scan_rows(output);
            if(network_count == previous_count) stable_polls++;
            else {
                previous_count = network_count;
                stable_polls = 0;
            }
            if(attempt >= 9 && network_count > 1 && stable_polls >= 2) break;
        }
    }
    if(!results_ready) {
        result->success = false;
        copy_last_line(result->message, sizeof(result->message), output);
        return;
    }
    snprintf(output, sizeof(output), "%s", latest_results);

    char connected_ssid[96];
    get_wpa_connected_ssid(interface_name, connected_ssid, sizeof(connected_ssid));
    char * line_save = NULL;
    for(char * line = strtok_r(output, "\r\n", &line_save); line != NULL;
        line = strtok_r(NULL, "\r\n", &line_save)) {
        char * field_save = NULL;
        char * bssid = strtok_r(line, "\t", &field_save);
        char * frequency = strtok_r(NULL, "\t", &field_save);
        char * signal = strtok_r(NULL, "\t", &field_save);
        char * flags = strtok_r(NULL, "\t", &field_save);
        char * ssid = strtok_r(NULL, "\t", &field_save);
        (void)frequency;
        if(bssid == NULL || signal == NULL || flags == NULL || ssid == NULL ||
           strchr(bssid, ':') == NULL) continue;
        settings_wifi_security_t security = classify_wifi_security(flags);
        add_wifi_network(result, ssid, signal_percent_from_dbm(atoi(signal)), security,
                         strcmp(ssid, connected_ssid) == 0);
    }
    result->success = true;
    snprintf(result->message, sizeof(result->message), "Found %d Wi-Fi networks", result->wifi_count);
}

static int split_escaped_fields(char * line, char * fields[], int max_fields)
{
    int count = 0;
    char * read_ptr = line;
    char * write_ptr = line;
    fields[count++] = write_ptr;
    while(*read_ptr != '\0') {
        if(*read_ptr == '\\' && read_ptr[1] != '\0') {
            read_ptr++;
            *write_ptr++ = *read_ptr++;
        }
        else if(*read_ptr == ':' && count < max_fields) {
            *write_ptr++ = '\0';
            read_ptr++;
            fields[count++] = write_ptr;
        }
        else *write_ptr++ = *read_ptr++;
    }
    *write_ptr = '\0';
    return count;
}

static void scan_wifi_nmcli(settings_backend_result_t * result)
{
    char output[COMMAND_OUTPUT_SIZE];
    char *const command[] = { "nmcli", "-t", "-f", "IN-USE,SSID,SIGNAL,SECURITY",
                              "device", "wifi", "list", "--rescan", "yes", NULL };
    if(run_command(command, output, sizeof(output)) != 0) {
        result->success = false;
        copy_last_line(result->message, sizeof(result->message), output);
        return;
    }
    char * line_save = NULL;
    for(char * line = strtok_r(output, "\r\n", &line_save); line != NULL;
        line = strtok_r(NULL, "\r\n", &line_save)) {
        char * fields[4] = { 0 };
        if(split_escaped_fields(line, fields, 4) != 4) continue;
        add_wifi_network(result, fields[1], atoi(fields[2]),
                         classify_nmcli_security(fields[3]),
                         strcmp(fields[0], "*") == 0);
    }
    result->success = true;
    snprintf(result->message, sizeof(result->message), "Found %d Wi-Fi networks", result->wifi_count);
}

static void quote_wpa_value(const char * input, char * output, size_t size)
{
    size_t used = 0;
    if(size == 0) return;
    output[used++] = '"';
    for(size_t i = 0; input[i] != '\0' && used + 2 < size; i++) {
        if(input[i] == '"' || input[i] == '\\') output[used++] = '\\';
        output[used++] = input[i];
    }
    if(used + 1 < size) output[used++] = '"';
    output[used] = '\0';
}

static int find_wpa_network(const char * interface_name, const char * ssid)
{
    char output[COMMAND_OUTPUT_SIZE];
    char * command[] = { "wpa_cli", "-i", (char *)interface_name, "list_networks", NULL };
    if(run_command(command, output, sizeof(output)) != 0) return -1;
    char * line_save = NULL;
    for(char * line = strtok_r(output, "\r\n", &line_save); line != NULL;
        line = strtok_r(NULL, "\r\n", &line_save)) {
        char * field_save = NULL;
        char * id = strtok_r(line, "\t", &field_save);
        char * name = strtok_r(NULL, "\t", &field_save);
        if(id != NULL && name != NULL && isdigit((unsigned char)id[0]) && strcmp(name, ssid) == 0)
            return atoi(id);
    }
    return -1;
}

static int add_wpa_network(const char * interface_name)
{
    char output[256];
    char * command[] = { "wpa_cli", "-i", (char *)interface_name, "add_network", NULL };
    if(run_command(command, output, sizeof(output)) != 0) return -1;
    char * end = output + strlen(output);
    while(end > output && !isdigit((unsigned char)end[-1])) end--;
    char * start = end;
    while(start > output && isdigit((unsigned char)start[-1])) start--;
    return start == end ? -1 : atoi(start);
}

static bool wpa_set_network(const char * interface_name, int network_id,
                            const char * field, const char * value,
                            char * output, size_t size)
{
    char id[16];
    snprintf(id, sizeof(id), "%d", network_id);
    char * command[] = { "wpa_cli", "-i", (char *)interface_name, "set_network",
                         id, (char *)field, (char *)value, NULL };
    return run_command(command, output, size) == 0 && output_has(output, "OK");
}

static bool is_hex_secret(const char * secret, size_t required_length)
{
    if(secret == NULL || strlen(secret) != required_length) return false;
    for(size_t i = 0; i < required_length; i++) {
        if(!isxdigit((unsigned char)secret[i])) return false;
    }
    return true;
}

static bool validate_wifi_secret(settings_wifi_security_t security,
                                 const char * secret,
                                 char * message, size_t message_size)
{
    size_t length = secret == NULL ? 0 : strlen(secret);
    switch(security) {
        case SETTINGS_WIFI_SECURITY_OPEN:
        case SETTINGS_WIFI_SECURITY_OWE:
            return true;
        case SETTINGS_WIFI_SECURITY_WPA_PSK:
        case SETTINGS_WIFI_SECURITY_WPA_PSK_SAE:
            if((length >= 8 && length <= 63) || is_hex_secret(secret, 64))
                return true;
            snprintf(message, message_size,
                     "WPA password must be 8-63 characters or 64 hex digits");
            return false;
        case SETTINGS_WIFI_SECURITY_WPA_SAE:
            if(length >= 1 && length <= 63) return true;
            snprintf(message, message_size,
                     "WPA3 password must be 1-63 characters");
            return false;
        case SETTINGS_WIFI_SECURITY_WEP:
            if(length == 5 || length == 13 ||
               is_hex_secret(secret, 10) || is_hex_secret(secret, 26))
                return true;
            snprintf(message, message_size,
                     "WEP key must be 5 or 13 characters, or 10 or 26 hex digits");
            return false;
        case SETTINGS_WIFI_SECURITY_ENTERPRISE:
            snprintf(message, message_size,
                     "Enterprise Wi-Fi is not supported");
            return false;
        default:
            snprintf(message, message_size,
                     "Unsupported Wi-Fi security type");
            return false;
    }
}

static bool configure_wpa_security(const char * interface_name, int network_id,
                                   settings_wifi_security_t security,
                                   const char * secret,
                                   char * output, size_t output_size)
{
    char quoted_secret[260];
    switch(security) {
        case SETTINGS_WIFI_SECURITY_OPEN:
            return wpa_set_network(interface_name, network_id, "key_mgmt", "NONE",
                                   output, output_size);
        case SETTINGS_WIFI_SECURITY_OWE:
            return wpa_set_network(interface_name, network_id, "key_mgmt", "OWE",
                                   output, output_size);
        case SETTINGS_WIFI_SECURITY_WPA_PSK:
        case SETTINGS_WIFI_SECURITY_WPA_PSK_SAE: {
            const char * key_mgmt =
                security == SETTINGS_WIFI_SECURITY_WPA_PSK ?
                "WPA-PSK" : "WPA-PSK SAE";
            const char * psk = secret;
            if(!is_hex_secret(secret, 64)) {
                quote_wpa_value(secret, quoted_secret, sizeof(quoted_secret));
                psk = quoted_secret;
            }
            return wpa_set_network(interface_name, network_id, "key_mgmt", key_mgmt,
                                   output, output_size) &&
                   wpa_set_network(interface_name, network_id, "psk", psk,
                                   output, output_size);
        }
        case SETTINGS_WIFI_SECURITY_WPA_SAE:
            quote_wpa_value(secret, quoted_secret, sizeof(quoted_secret));
            return wpa_set_network(interface_name, network_id, "key_mgmt", "SAE",
                                   output, output_size) &&
                   wpa_set_network(interface_name, network_id, "sae_password",
                                   quoted_secret, output, output_size);
        case SETTINGS_WIFI_SECURITY_WEP: {
            const char * wep_key = secret;
            if(!is_hex_secret(secret, 10) && !is_hex_secret(secret, 26)) {
                quote_wpa_value(secret, quoted_secret, sizeof(quoted_secret));
                wep_key = quoted_secret;
            }
            return wpa_set_network(interface_name, network_id, "key_mgmt", "NONE",
                                   output, output_size) &&
                   wpa_set_network(interface_name, network_id, "wep_key0", wep_key,
                                   output, output_size) &&
                   wpa_set_network(interface_name, network_id, "wep_tx_keyidx", "0",
                                   output, output_size);
        }
        default:
            return false;
    }
}

static void connect_wifi_wpa(settings_backend_t * backend,
                             settings_backend_result_t * result)
{
    if(!validate_wifi_secret(backend->wifi_security, backend->secret,
                             result->message, sizeof(result->message))) {
        result->success = false;
        return;
    }

    char interface_name[32];
    find_wifi_interface(interface_name, sizeof(interface_name));
    int network_id = find_wpa_network(interface_name, backend->argument);
    if(network_id < 0) network_id = add_wpa_network(interface_name);
    if(network_id < 0) {
        result->success = false;
        snprintf(result->message, sizeof(result->message), "Unable to create Wi-Fi profile");
        return;
    }

    char output[COMMAND_OUTPUT_SIZE];
    char quoted_ssid[200];
    quote_wpa_value(backend->argument, quoted_ssid, sizeof(quoted_ssid));
    bool configured = wpa_set_network(interface_name, network_id, "ssid", quoted_ssid,
                                      output, sizeof(output));
    configured = configured && configure_wpa_security(
        interface_name, network_id, backend->wifi_security, backend->secret,
        output, sizeof(output));
    if(!configured) {
        result->success = false;
        copy_last_line(result->message, sizeof(result->message), output);
        return;
    }

    char id[16];
    snprintf(id, sizeof(id), "%d", network_id);
    char * enable[] = { "wpa_cli", "-i", interface_name, "enable_network", id, NULL };
    run_command(enable, output, sizeof(output));
    char * select[] = { "wpa_cli", "-i", interface_name, "select_network", id, NULL };
    if(run_command(select, output, sizeof(output)) != 0 || !output_has(output, "OK")) {
        result->success = false;
        copy_last_line(result->message, sizeof(result->message), output);
        return;
    }

    char connected_ssid[96];
    for(int attempt = 0; attempt < 15; attempt++) {
        sleep(1);
        get_wpa_connected_ssid(interface_name, connected_ssid, sizeof(connected_ssid));
        if(strcmp(connected_ssid, backend->argument) == 0) {
            char * save[] = { "wpa_cli", "-i", interface_name, "save_config", NULL };
            run_command(save, output, sizeof(output));
            if(!clear_wifi_ipv4(interface_name, output, sizeof(output))) {
                result->success = false;
                snprintf(result->message, sizeof(result->message),
                         "Connected to Wi-Fi, but old IPv4 address could not be cleared");
                return;
            }
            result->success = acquire_wifi_ipv4(interface_name, output, sizeof(output));
            if(result->success)
                snprintf(result->message, sizeof(result->message),
                         "Connected to %s", backend->argument);
            else
                snprintf(result->message, sizeof(result->message),
                         "Connected to Wi-Fi, but IPv4 configuration failed");
            return;
        }
    }
    result->success = false;
    snprintf(result->message, sizeof(result->message), "Connection timed out. Check password and signal.");
}

static void connect_wifi_nmcli(settings_backend_t * backend,
                               settings_backend_result_t * result)
{
    if(!validate_wifi_secret(backend->wifi_security, backend->secret,
                             result->message, sizeof(result->message))) {
        result->success = false;
        return;
    }
    char output[COMMAND_OUTPUT_SIZE];
    char * open_command[] = { "nmcli", "device", "wifi", "connect", backend->argument, NULL };
    char * secure_command[] = { "nmcli", "device", "wifi", "connect", backend->argument,
                                "password", backend->secret, NULL };
    bool passwordless = backend->wifi_security == SETTINGS_WIFI_SECURITY_OPEN ||
                        backend->wifi_security == SETTINGS_WIFI_SECURITY_OWE;
    int status = run_command(passwordless ? open_command : secure_command,
                             output, sizeof(output));
    result->success = status == 0;
    if(result->success) snprintf(result->message, sizeof(result->message), "Connected to %s", backend->argument);
    else copy_last_line(result->message, sizeof(result->message), output);
}

static bool valid_bt_address(const char * address)
{
    if(address == NULL || strlen(address) != 17) return false;
    for(int i = 0; i < 17; i++) {
        if((i + 1) % 3 == 0) {
            if(address[i] != ':') return false;
        }
        else if(!isxdigit((unsigned char)address[i])) return false;
    }
    return true;
}

#define BT_SCAN_ADDRESS_LIMIT 64

typedef struct {
    char address[BT_SCAN_ADDRESS_LIMIT][18];
    char name[BT_SCAN_ADDRESS_LIMIT][96];
    bool has_name_property[BT_SCAN_ADDRESS_LIMIT];
    int count;
    bool started;
} bt_scan_addresses_t;

static bool bluetooth_name_is_address(const char * name, const char * address);

static bool bt_scan_contains(const bt_scan_addresses_t * addresses,
                             const char * address)
{
    for(int i = 0; i < addresses->count; i++) {
        if(strcmp(addresses->address[i], address) == 0) return true;
    }
    return false;
}

static void bt_scan_add(bt_scan_addresses_t * addresses, const char * address)
{
    if(!valid_bt_address(address) ||
       bt_scan_contains(addresses, address) ||
       addresses->count >= BT_SCAN_ADDRESS_LIMIT)
        return;

    snprintf(addresses->address[addresses->count],
             sizeof(addresses->address[addresses->count]),
             "%s", address);
    addresses->count++;
}

static void collect_bt_scan_line(char * line, bt_scan_addresses_t * addresses,
                                 bool * discovering)
{
    if(strcmp(line, "Discovery started") == 0) {
        addresses->started = true;
        *discovering = true;
        return;
    }
    if(strcmp(line, "Discovery stopped") == 0) {
        *discovering = false;
        return;
    }
    if(!*discovering) return;
    char * event = strncmp(line, "[NEW] Device ", 13) == 0 ? line : NULL;
    bool is_new = event != NULL;
    if(event == NULL && strncmp(line, "[CHG] Device ", 13) == 0) event = line;
    if(event == NULL) return;
    const char * value = event + 13;
    if(strlen(value) < 18 || value[17] != ' ') return;
    char address[18];
    memcpy(address, value, 17);
    address[17] = '\0';
    if(!valid_bt_address(address)) return;
    for(int i = 0; i < 17; i++) address[i] = (char)toupper((unsigned char)address[i]);
    bt_scan_add(addresses, address);
    value += 18;
    bool is_name_property = false;
    if(!is_new) {
        if(strncmp(value, "Name: ", 6) == 0) {
            value += 6;
            is_name_property = true;
        }
        else if(strncmp(value, "Alias: ", 7) == 0) value += 7;
        else return;
    }
    if(value[0] == '\0' || strcmp(value, "<unknown>") == 0 ||
       bluetooth_name_is_address(value, address)) return;
    for(int i = 0; i < addresses->count; i++) {
        if(strcmp(addresses->address[i], address) == 0) {
            if(addresses->has_name_property[i] && !is_name_property) return;
            snprintf(addresses->name[i], sizeof(addresses->name[i]), "%s", value);
            addresses->has_name_property[i] = is_name_property;
            return;
        }
    }
}

static bool bluez_device_path(const char * address, char * path, size_t path_size)
{
    char interface_name[32];
    if(!find_bluetooth_interface(interface_name, sizeof(interface_name)) ||
       !valid_bt_address(address))
        return false;

    char encoded_address[18];
    snprintf(encoded_address, sizeof(encoded_address), "%s", address);
    for(size_t i = 0; encoded_address[i] != '\0'; i++) {
        if(encoded_address[i] == ':') encoded_address[i] = '_';
    }
    snprintf(path, path_size, "/org/bluez/%s/dev_%s",
             interface_name, encoded_address);
    return true;
}

static bool bluez_get_boolean(const char * object_path, const char * interface_name,
                              const char * property, bool * value,
                              char * output, size_t output_size)
{
    char * command[] = {
        "busctl", "--system", "get-property", "org.bluez",
        (char *)object_path, (char *)interface_name, (char *)property, NULL
    };
    if(run_command(command, output, output_size) != 0) return false;
    if(output_has(output, "b true")) {
        *value = true;
        return true;
    }
    if(output_has(output, "b false")) {
        *value = false;
        return true;
    }
    return false;
}

static bool compact_bt_address(const char * text, char compact[13])
{
    size_t used = 0;
    for(size_t i = 0; text[i] != '\0'; i++) {
        unsigned char character = (unsigned char)text[i];
        if(isxdigit(character)) {
            if(used >= 12) return false;
            compact[used++] = (char)toupper(character);
        }
        else if(character != ':' && character != '-') return false;
    }
    if(used != 12) return false;
    compact[used] = '\0';
    return true;
}

static bool bluetooth_name_is_address(const char * name, const char * address)
{
    char compact_name[13];
    char compact_address[13];
    return compact_bt_address(name, compact_name) &&
           compact_bt_address(address, compact_address) &&
           strcmp(compact_name, compact_address) == 0;
}

static bool bluetooth_device_is_named(const settings_bt_device_t * device)
{
    return device->name[0] != '\0' && strcmp(device->name, "Unnamed device") != 0;
}

static int bluetooth_device_priority(const settings_bt_device_t * device)
{
    if(device->connected) return 2;
    return bluetooth_device_is_named(device) ? 1 : 0;
}

static void add_bluetooth_device(settings_backend_result_t * result,
                                 const settings_bt_device_t * device)
{
    for(int i = 0; i < result->bluetooth_count; i++) {
        if(strcmp(result->bluetooth[i].address, device->address) == 0) {
            char previous_name[sizeof(device->name)];
            snprintf(previous_name, sizeof(previous_name), "%s", result->bluetooth[i].name);
            result->bluetooth[i] = *device;
            if(!bluetooth_device_is_named(device))
                snprintf(result->bluetooth[i].name, sizeof(result->bluetooth[i].name),
                         "%s", previous_name);
            return;
        }
    }

    if(result->bluetooth_count < SETTINGS_MAX_BT_DEVICES) {
        result->bluetooth[result->bluetooth_count++] = *device;
        return;
    }

    int replacement = -1;
    for(int i = result->bluetooth_count - 1; i >= 0; i--) {
        if(bluetooth_device_priority(&result->bluetooth[i]) >=
           bluetooth_device_priority(device))
            continue;
        if(replacement < 0 ||
           bluetooth_device_priority(&result->bluetooth[i]) <
           bluetooth_device_priority(&result->bluetooth[replacement]))
            replacement = i;
    }
    if(replacement >= 0) result->bluetooth[replacement] = *device;
}

static void prioritize_bluetooth_devices(settings_backend_result_t * result)
{
    for(int i = 1; i < result->bluetooth_count; i++) {
        settings_bt_device_t device = result->bluetooth[i];
        int destination = i;
        while(destination > 0 &&
              bluetooth_device_priority(&device) >
              bluetooth_device_priority(&result->bluetooth[destination - 1])) {
            result->bluetooth[destination] = result->bluetooth[destination - 1];
            destination--;
        }
        result->bluetooth[destination] = device;
    }
}

static void finish_bluetooth_scan(settings_backend_result_t * result,
                                  const bt_scan_addresses_t * scanned_addresses)
{
    prioritize_bluetooth_devices(result);
    result->success = true;
    if(result->bluetooth_count == 0)
        snprintf(result->message, sizeof(result->message),
                 "No nearby Bluetooth devices found");
    else if(scanned_addresses->count == 0)
        snprintf(result->message, sizeof(result->message),
                 "No nearby devices; showing %d connected devices",
                 result->bluetooth_count);
    else
        snprintf(result->message, sizeof(result->message),
                 "Showing %d nearby or connected Bluetooth devices",
                 result->bluetooth_count);
}

typedef struct {
    bt_scan_addresses_t observed;
    bt_scan_addresses_t known_names;
    settings_backend_result_t connected;
    char line[1024];
    size_t used;
    int escape_state;
    bool overflow;
    bool requested;
    unsigned connected_markers;
    bool discovering;
    bool failed;
    char error[256];
} bt_scan_stream_t;

static void remove_bluetooth_address(bt_scan_addresses_t * addresses, const char * address)
{
    for(int i = 0; i < addresses->count; i++) {
        if(strcmp(addresses->address[i], address) != 0) continue;
        for(int j = i + 1; j < addresses->count; j++) {
            memcpy(addresses->address[j - 1], addresses->address[j], sizeof(addresses->address[j]));
            memcpy(addresses->name[j - 1], addresses->name[j], sizeof(addresses->name[j]));
            addresses->has_name_property[j - 1] = addresses->has_name_property[j];
        }
        addresses->count--;
        memset(addresses->name[addresses->count], 0, sizeof(addresses->name[0]));
        addresses->has_name_property[addresses->count] = false;
        return;
    }
}

static void collect_bt_stream_line(bt_scan_stream_t * stream)
{
    char * line = stream->line;
    if(line[0] == '[') {
        char * prompt = strchr(line, ']');
        if(prompt != NULL && prompt[1] == '>') line = prompt + 2;
    }
    while(*line == ' ') line++;
    if(stream->requested && strncmp(line, "Version ", 8) == 0 && stream->connected_markers < 2) {
        stream->connected_markers++;
        return;
    }
    if(strncmp(line, "Failed to start discovery", 25) == 0 ||
       strcmp(line, "No default controller available") == 0 ||
       strcmp(line, "bluetoothctl is unavailable") == 0) {
        stream->failed = true;
        snprintf(stream->error, sizeof(stream->error), "%.255s", line);
    }

    /* Startup names may enrich a live observation, but never establish presence. */
    bool accepting_names = true;
    collect_bt_scan_line(line, &stream->known_names, &accepting_names);

    char * event = NULL;
    if(strncmp(line, "Device ", 7) == 0) event = line;
    else if(strncmp(line, "[NEW] Device ", 13) == 0 ||
            strncmp(line, "[CHG] Device ", 13) == 0 ||
            strncmp(line, "[DEL] Device ", 13) == 0) event = line + 6;
    if(event != NULL && strlen(event + 7) >= 17) {
        settings_bt_device_t device = {0};
        memcpy(device.address, event + 7, 17);
        for(int i = 0; i < 17; i++) device.address[i] = (char)toupper((unsigned char)device.address[i]);
        if(valid_bt_address(device.address)) {
            const char * value = event + 24;
            while(*value == ' ') value++;
            bool removed = strncmp(line, "[DEL] Device ", 13) == 0;
            bool changed = strncmp(line, "[CHG] Device ", 13) == 0;
            bool connection_change = changed && strncmp(value, "Connected: ", 11) == 0;
            if(removed || (connection_change && strcmp(value + 11, "no") == 0)) {
                for(int i = 0; i < stream->connected.bluetooth_count; i++) {
                    if(strcmp(stream->connected.bluetooth[i].address, device.address) != 0) continue;
                    memmove(&stream->connected.bluetooth[i], &stream->connected.bluetooth[i + 1],
                            (size_t)(stream->connected.bluetooth_count - i - 1) * sizeof(device));
                    stream->connected.bluetooth_count--;
                    break;
                }
            }
            if(removed) {
                remove_bluetooth_address(&stream->observed, device.address);
                remove_bluetooth_address(&stream->known_names, device.address);
                return;
            }
            /* Plain Device lines belong only to our devices Connected command. */
            bool connected_reply = stream->connected_markers == 1 && event == line;
            if(connected_reply || (connection_change && strcmp(value + 11, "yes") == 0)) {
                device.connected = true;
                snprintf(device.name, sizeof(device.name), "%s",
                         connected_reply && value[0] && strcmp(value, "<unknown>") != 0 &&
                         !bluetooth_name_is_address(value, device.address) ?
                         value : "Unnamed device");
                add_bluetooth_device(&stream->connected, &device);
            }
            if(connection_change || (changed &&
               (strncmp(value, "Paired: ", 8) == 0 || strncmp(value, "Trusted: ", 9) == 0))) return;
        }
    }
    collect_bt_scan_line(line, &stream->observed, &stream->discovering);
}

static void feed_bt_scan_stream(bt_scan_stream_t * stream, const char * data, size_t size)
{
    /* Escape sequences and lines can be split across any two pipe reads. */
    for(size_t i = 0; i < size; i++) {
        unsigned char c = (unsigned char)data[i];
        if(stream->escape_state == 1) {
            stream->escape_state = c == '[' ? 2 : 0;
            continue;
        }
        if(stream->escape_state == 2) {
            if(c >= 0x40 && c <= 0x7e) stream->escape_state = 0;
            continue;
        }
        if(c == 0x1b) { stream->escape_state = 1; continue; }
        if(c == '\r' || c == '\n') {
            if(!stream->overflow) collect_bt_stream_line(stream);
            stream->used = 0;
            stream->line[0] = '\0';
            stream->overflow = false;
        }
        else if(c >= 0x20) {
            if(stream->used + 1 < sizeof(stream->line)) {
                stream->line[stream->used++] = (char)c;
                stream->line[stream->used] = '\0';
            }
            else stream->overflow = true;
        }
    }
}

static void build_bt_scan_result(const bt_scan_stream_t * stream, settings_backend_result_t * result)
{
    memset(result->bluetooth, 0, sizeof(result->bluetooth));
    result->bluetooth_count = 0;
    for(int i = 0; i < stream->connected.bluetooth_count + stream->observed.count; i++) {
        settings_bt_device_t device = {0};
        if(i < stream->connected.bluetooth_count) device = stream->connected.bluetooth[i];
        else {
            int index = i - stream->connected.bluetooth_count;
            snprintf(device.address, sizeof(device.address), "%s", stream->observed.address[index]);
            snprintf(device.name, sizeof(device.name), "%s", stream->observed.name[index]);
            for(int j = 0; j < stream->connected.bluetooth_count; j++)
                if(strcmp(device.address, stream->connected.bluetooth[j].address) == 0)
                    device.connected = true;
        }
        if(!bluetooth_device_is_named(&device)) {
            for(int j = 0; j < stream->known_names.count; j++) {
                if(strcmp(device.address, stream->known_names.address[j]) == 0 && stream->known_names.name[j][0]) {
                    snprintf(device.name, sizeof(device.name), "%s", stream->known_names.name[j]);
                    break;
                }
            }
        }
        if(!device.name[0]) snprintf(device.name, sizeof(device.name), "Unnamed device");
        add_bluetooth_device(result, &device);
    }
    prioritize_bluetooth_devices(result);
}

static void publish_bt_scan_result(settings_backend_result_t * result)
{
    if(command_backend == NULL) return;
    pthread_mutex_lock(&command_backend->lock);
    if(!command_backend->cancel_requested) {
        command_backend->result = *result;
        command_backend->result.partial = true;
        command_backend->result_ready = true;
    }
    pthread_mutex_unlock(&command_backend->lock);
}

static bool send_bt_scan_command(int fd, const char * command)
{
    size_t length = strlen(command);
    ssize_t written;
    do { written = send(fd, command, length, MSG_NOSIGNAL); } while(written < 0 && errno == EINTR);
    return written == (ssize_t)length;
}

static void run_bt_scan_session(char *const argv[], settings_backend_result_t * result)
{
    int sockets[2];
    if(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) != 0) {
        snprintf(result->message, sizeof(result->message), "Bluetooth session: %s", strerror(errno));
        return;
    }
    pid_t pid = fork();
    if(pid == 0) {
        if(setpgid(0, 0) != 0) _exit(126);
        close(sockets[0]);
        if(dup2(sockets[1], STDIN_FILENO) < 0 || dup2(sockets[1], STDOUT_FILENO) < 0 ||
           dup2(sockets[1], STDERR_FILENO) < 0) _exit(126);
        if(sockets[1] > STDERR_FILENO) close(sockets[1]);
        execvp(argv[0], argv);
        dprintf(STDERR_FILENO, "bluetoothctl is unavailable\n");
        _exit(127);
    }
    close(sockets[1]);
    if(pid < 0) {
        close(sockets[0]);
        snprintf(result->message, sizeof(result->message), "Bluetooth session: %s", strerror(errno));
        return;
    }
    setpgid(pid, pid);
    int flags = fcntl(sockets[0], F_GETFL, 0);
    int status = 0;
    if(flags < 0 || fcntl(sockets[0], F_SETFL, flags | O_NONBLOCK) < 0) {
        close(sockets[0]);
        stop_command(pid, &status);
        snprintf(result->message, sizeof(result->message), "Unable to read Bluetooth session");
        return;
    }

    bt_scan_stream_t stream = {0};
    int64_t started_at = monotonic_milliseconds();
    int64_t discovery_end = 0, stop_deadline = 0;
    bool child_done = false, completed = false;
    snprintf(result->message, sizeof(result->message), "Bluetooth discovery did not start");
    build_bt_scan_result(&stream, result);
    publish_bt_scan_result(result);
    /* BlueZ attaches stdin only after its initial D-Bus object cache is ready. */
    /* Version replies delimit the connected list from unsolicited startup output. */
    stream.requested = send_bt_scan_command(sockets[0],
        "version\ndevices Connected\nversion\nscan on\n");
    while(stream.requested && !operation_stopped()) {
        char buffer[1024];
        bool closed = false;
        for(int reads = 0; reads < 16; reads++) {
            ssize_t count = read(sockets[0], buffer, sizeof(buffer));
            if(count > 0) feed_bt_scan_stream(&stream, buffer, (size_t)count);
            else if(count < 0 && errno == EINTR) continue;
            else {
                closed = count == 0 || (errno != EAGAIN && errno != EWOULDBLOCK);
                break;
            }
        }
        settings_backend_result_t snapshot = *result;
        build_bt_scan_result(&stream, result);
        if(snapshot.bluetooth_count != result->bluetooth_count ||
           memcmp(snapshot.bluetooth, result->bluetooth, sizeof(result->bluetooth)) != 0)
            publish_bt_scan_result(result);
        if(stream.failed) {
            snprintf(result->message, sizeof(result->message), "%s", stream.error);
            break;
        }
        if(closed) break;
        pid_t waited = waitpid(pid, &status, WNOHANG);
        if(waited == pid || (waited < 0 && errno == ECHILD)) {
            child_done = true;
            break;
        }
        int64_t now = monotonic_milliseconds();
        if(stream.observed.started && discovery_end == 0) discovery_end = now + BT_DISCOVERY_MS;
        if(discovery_end == 0 && now - started_at >= 2500) break;
        if(discovery_end && !stream.discovering) {
            completed = stop_deadline != 0;
            if(!completed) snprintf(result->message, sizeof(result->message), "Bluetooth discovery stopped unexpectedly");
            break;
        }
        if(discovery_end && now >= discovery_end && stop_deadline == 0) {
            if(!send_bt_scan_command(sockets[0], "scan off\n")) break;
            stop_deadline = now + 500;
        }
        if(stop_deadline && now >= stop_deadline) {
            /* Disconnecting this client also releases its BlueZ discovery session. */
            completed = true;
            break;
        }
        struct pollfd descriptor = { .fd = sockets[0], .events = POLLIN | POLLHUP };
        if(poll(&descriptor, 1, 50) < 0 && errno != EINTR) break;
    }
    if(!child_done) {
        send_bt_scan_command(sockets[0], "scan off\nquit\n");
        stop_command(pid, &status);
    }
    close(sockets[0]);
    if(completed && !stream.failed) finish_bluetooth_scan(result, &stream.observed);
    else if(stream.observed.started && !stream.failed && !operation_stopped())
        snprintf(result->message, sizeof(result->message), "Bluetooth scan session ended unexpectedly");
}

static void scan_bluetooth(settings_backend_result_t * result)
{
    char * command[] = { "bluetoothctl", NULL };
    run_bt_scan_session(command, result);
}

static void connect_bluetooth(settings_backend_t * backend,
                              settings_backend_result_t * result)
{
    if(!valid_bt_address(backend->argument)) {
        result->success = false;
        snprintf(result->message, sizeof(result->message), "Invalid Bluetooth device address");
        return;
    }
    char output[COMMAND_OUTPUT_SIZE];
    char * pair[] = { "bluetoothctl", "--agent", "NoInputNoOutput",
                      "--timeout", "15", "pair", backend->argument, NULL };
    int pair_status = run_command(pair, output, sizeof(output));
    char object_path[96];
    object_path[0] = '\0';
    char property_output[1024];
    bool paired = false;
    bool pair_state_known =
        bluez_device_path(backend->argument, object_path, sizeof(object_path)) &&
        bluez_get_boolean(object_path, "org.bluez.Device1", "Paired", &paired,
                          property_output, sizeof(property_output));
    if(pair_status != 0 && (!pair_state_known || !paired) &&
       !output_has(output, "AlreadyExists") &&
       !output_has(output, "already paired")) {
        result->success = false;
        copy_last_line(result->message, sizeof(result->message), output);
        return;
    }
    char * trust[] = { "bluetoothctl", "trust", backend->argument, NULL };
    run_command(trust, output, sizeof(output));
    char * connect[] = { "bluetoothctl", "--timeout", "15", "connect", backend->argument, NULL };
    int status = run_command(connect, output, sizeof(output));

    bool connected = false;
    bool connection_state_known = false;
    if(object_path[0] != '\0') {
        for(int attempt = 0; attempt < 8; attempt++) {
            connection_state_known = bluez_get_boolean(
                object_path, "org.bluez.Device1", "Connected", &connected,
                property_output, sizeof(property_output));
            if(connection_state_known && connected) break;
            usleep(250 * 1000);
        }
    }
    result->success = connection_state_known ? connected : status == 0;
    if(result->success) snprintf(result->message, sizeof(result->message), "Bluetooth device connected");
    else if(connection_state_known)
        snprintf(result->message, sizeof(result->message),
                 "Bluetooth connection did not become active");
    else copy_last_line(result->message, sizeof(result->message), output);
}

static void rotate_screen(const char * degrees, settings_backend_result_t * result)
{
    const char * transform = NULL;
    if(strcmp(degrees, "0") == 0) transform = "normal";
    else if(strcmp(degrees, "90") == 0) transform = "rotate-90";
    else if(strcmp(degrees, "180") == 0) transform = "rotate-180";
    else if(strcmp(degrees, "270") == 0) transform = "rotate-270";
    if(transform == NULL) {
        result->success = false;
        snprintf(result->message, sizeof(result->message), "Invalid screen rotation angle");
        return;
    }

    char output[COMMAND_OUTPUT_SIZE];
    char * command[] = { "weston-rotate", (char *)transform, NULL };
    result->success = run_command(command, output, sizeof(output)) == 0;
    if(result->success) {
        /* weston-rotate reports delivery, not the compositor's applied state. */
        snprintf(result->message, sizeof(result->message),
                 "Screen rotation requested: %s degrees", degrees);
    }
    else {
        char detail[160];
        copy_last_line(detail, sizeof(detail), output);
        snprintf(result->message, sizeof(result->message), "Screen rotation failed: %s", detail);
    }
}

static void shutdown_system(settings_backend_result_t * result, bool systemd)
{
    char output[COMMAND_OUTPUT_SIZE];
    char * systemd_command[] = { "systemctl", "--no-ask-password", "--no-block", "poweroff", NULL };
    char * init_command[] = { "poweroff", NULL };
    result->success = run_command(systemd ? systemd_command : init_command,
                                  output, sizeof(output)) == 0;
    if(result->success)
        snprintf(result->message, sizeof(result->message), "Shutting down...");
    else {
        char detail[160];
        copy_last_line(detail, sizeof(detail), output);
        snprintf(result->message, sizeof(result->message), "Shutdown failed: %s", detail);
    }
}

static void * worker_main(void * data)
{
    settings_backend_t * backend = data;
    command_backend = backend;
    operation_deadline = 0;
    if(backend->task == SETTINGS_TASK_BT_POWER)
        operation_deadline = monotonic_milliseconds() + BT_POWER_TIMEOUT_MS;
    else if(backend->task == SETTINGS_TASK_BT_SCAN)
        operation_deadline = monotonic_milliseconds() + BT_SCAN_TIMEOUT_MS;
    else if(backend->task == SETTINGS_TASK_SHUTDOWN)
        operation_deadline = monotonic_milliseconds() + SHUTDOWN_TIMEOUT_MS;
    else if(backend->task == SETTINGS_TASK_SCREEN_ROTATION)
        operation_deadline = monotonic_milliseconds() + ROTATION_TIMEOUT_MS;
    settings_backend_result_t result;
    memset(&result, 0, sizeof(result));
    result.task = backend->task;
    char output[COMMAND_OUTPUT_SIZE];
    bool use_wpa = false;
    if(backend->task == SETTINGS_TASK_WIFI_POWER ||
       backend->task == SETTINGS_TASK_WIFI_SCAN ||
       backend->task == SETTINGS_TASK_WIFI_CONNECT)
        use_wpa = wpa_cli_available();

    switch(backend->task) {
        case SETTINGS_TASK_INITIALIZE:
            result.wifi_on = query_wifi_power(output, sizeof(output));
            result.bluetooth_on = query_bluetooth_power(output, sizeof(output));
            result.success = true;
            snprintf(result.message, sizeof(result.message), "Device status updated");
            break;
        case SETTINGS_TASK_WIFI_POWER: {
            bool ok;
            if(use_wpa) ok = set_wpa_power(backend->requested_power, output, sizeof(output));
            else {
                char * on[] = { "nmcli", "radio", "wifi", "on", NULL };
                char * off[] = { "nmcli", "radio", "wifi", "off", NULL };
                ok = run_command(backend->requested_power ? on : off, output, sizeof(output)) == 0;
            }
            result.success = ok;
            result.wifi_on = ok ? backend->requested_power : query_wifi_power(output, sizeof(output));
            if(ok) snprintf(result.message, sizeof(result.message), "Wi-Fi turned %s", result.wifi_on ? "on" : "off");
            else copy_last_line(result.message, sizeof(result.message), output);
            break;
        }
        case SETTINGS_TASK_WIFI_SCAN:
            result.wifi_on = query_wifi_power(output, sizeof(output));
            if(!result.wifi_on) {
                result.success = false;
                snprintf(result.message, sizeof(result.message), "Turn on Wi-Fi first");
            }
            else if(use_wpa) scan_wifi_wpa(&result);
            else scan_wifi_nmcli(&result);
            break;
        case SETTINGS_TASK_WIFI_CONNECT:
            if(use_wpa) connect_wifi_wpa(backend, &result);
            else connect_wifi_nmcli(backend, &result);
            result.wifi_on = true;
            break;
        case SETTINGS_TASK_BT_POWER: {
            char state_output[COMMAND_OUTPUT_SIZE] = "";
            bool current_power = false;
            if(backend->requested_power) {
                char *const unblock[] = { "rfkill", "unblock", "bluetooth", NULL };
                run_command(unblock, output, sizeof(output));
                if(!prepare_bluetooth_adapter(&current_power, state_output,
                                              sizeof(state_output))) {
                    result.bluetooth_on = false;
                    result.success = false;
                    copy_last_line(result.message, sizeof(result.message),
                                   state_output);
                    break;
                }
            }

            char * on[] = { "bluetoothctl", "--timeout", "5", "power", "on", NULL };
            char * off[] = { "bluetoothctl", "--timeout", "5", "power", "off", NULL };
            bool dbus_set = set_bluetooth_dbus_power(
                backend->requested_power, output, sizeof(output));

            if(!dbus_set && !operation_stopped())
                run_command(backend->requested_power ? on : off, output, sizeof(output));
            bool desired_state = wait_for_bluetooth_power(
                backend->requested_power, &current_power,
                state_output, sizeof(state_output));
            bool state_known = desired_state || query_bluetooth_dbus_power_state(
                &current_power, state_output, sizeof(state_output));
            result.bluetooth_state_known = state_known;
            result.bluetooth_on = state_known ? current_power : !backend->requested_power;
            result.success = desired_state || (state_known &&
                             current_power == backend->requested_power);
            if(result.success) snprintf(result.message, sizeof(result.message), "Bluetooth turned %s", result.bluetooth_on ? "on" : "off");
            else if(state_known) snprintf(result.message, sizeof(result.message),
                                          "Bluetooth controller remained %s",
                                          current_power ? "on" : "off");
            else if(output[0] != '\0')
                copy_last_line(result.message, sizeof(result.message), output);
            else
                copy_last_line(result.message, sizeof(result.message), state_output);
            break;
        }
        case SETTINGS_TASK_BT_SCAN:
            result.bluetooth_state_known = query_bluetooth_dbus_power_state(
                &result.bluetooth_on, output, sizeof(output));
            if(!result.bluetooth_state_known) {
                result.success = false;
                copy_last_line(result.message, sizeof(result.message), output);
            }
            else if(!result.bluetooth_on) {
                result.success = false;
                snprintf(result.message, sizeof(result.message), "Turn on Bluetooth first");
            }
            else scan_bluetooth(&result);
            break;
        case SETTINGS_TASK_BT_CONNECT:
            connect_bluetooth(backend, &result);
            result.bluetooth_on = true;
            break;
        case SETTINGS_TASK_SHUTDOWN:
            shutdown_system(&result, access("/run/systemd/system", F_OK) == 0);
            break;
        case SETTINGS_TASK_SCREEN_ROTATION:
            rotate_screen(backend->argument, &result);
            break;
        default:
            result.success = false;
            snprintf(result.message, sizeof(result.message), "Unknown operation");
            break;
    }

    /* Cleanup must not turn an already completed discovery into a timeout. */
    result.timed_out = operation_expired() &&
                      !(result.task == SETTINGS_TASK_BT_SCAN && result.success);
    pthread_mutex_lock(&backend->lock);
    result.cancelled = backend->cancel_requested;
    if(result.cancelled || result.timed_out) {
        result.success = false;
        snprintf(result.message, sizeof(result.message), "%s",
                 result.cancelled ? "Scan stopped" :
                 result.task == SETTINGS_TASK_SHUTDOWN ? "Shutdown request timed out" :
                 result.task == SETTINGS_TASK_SCREEN_ROTATION ? "Screen rotation request timed out" :
                 result.task == SETTINGS_TASK_BT_SCAN ?
                 "Bluetooth scan timed out" : "Bluetooth power change timed out");
    }
    backend->result = result;
    backend->result_ready = true;
    backend->busy = false;
    pthread_mutex_unlock(&backend->lock);
    return NULL;
}

void settings_backend_init(settings_backend_t * backend)
{
    memset(backend, 0, sizeof(*backend));
    pthread_mutex_init(&backend->lock, NULL);
}

void settings_backend_deinit(settings_backend_t * backend)
{
    pthread_mutex_destroy(&backend->lock);
}

bool settings_backend_submit(settings_backend_t * backend, settings_task_t task,
                             bool requested_power,
                             settings_wifi_security_t wifi_security,
                             const char * argument,
                             const char * secret)
{
    pthread_mutex_lock(&backend->lock);
    if(backend->busy) {
        pthread_mutex_unlock(&backend->lock);
        return false;
    }
    backend->busy = true;
    backend->cancel_requested = false;
    backend->result_ready = false;
    backend->task = task;
    backend->requested_power = requested_power;
    backend->wifi_security = wifi_security;
    snprintf(backend->argument, sizeof(backend->argument), "%s", argument ? argument : "");
    snprintf(backend->secret, sizeof(backend->secret), "%s", secret ? secret : "");
    pthread_t worker;
    int status = pthread_create(&worker, NULL, worker_main, backend);
    if(status != 0) {
        backend->busy = false;
        pthread_mutex_unlock(&backend->lock);
        return false;
    }
    pthread_detach(worker);
    pthread_mutex_unlock(&backend->lock);
    return true;
}

bool settings_backend_poll(settings_backend_t * backend,
                           settings_backend_result_t * result)
{
    pthread_mutex_lock(&backend->lock);
    bool ready = backend->result_ready;
    if(ready) {
        *result = backend->result;
        backend->result_ready = false;
    }
    pthread_mutex_unlock(&backend->lock);
    return ready;
}

bool settings_backend_cancel_scan(settings_backend_t * backend)
{
    pthread_mutex_lock(&backend->lock);
    bool cancellable = backend->busy && backend->task == SETTINGS_TASK_BT_SCAN;
    if(cancellable) backend->cancel_requested = true;
    pthread_mutex_unlock(&backend->lock);
    return cancellable;
}
