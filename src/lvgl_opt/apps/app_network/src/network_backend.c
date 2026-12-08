#include "network_backend.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <ifaddrs.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define SYS_NET_PATH "/sys/class/net"
#define PROC_ROUTE_PATH "/proc/net/route"
#define DEFAULT_NETWORK_INTERFACE "enu1u1"
#define DEFAULT_STATIC_ADDRESS "192.168.4.10"
#ifndef NETWORKD_STATE_DIR
#define NETWORKD_STATE_DIR "/run/systemd/netif"
#endif
#ifndef NETWORK_DHCP_WAIT_SECONDS
#define NETWORK_DHCP_WAIT_SECONDS 10
#endif

static pid_t test_pid = -1;
static int progress_fd = -1;
static unsigned int tested_index;
static char tested_interface[32];
static char tested_address[16];
static int completed_code = -1;
static network_test_state_t test_state = NETWORK_TEST_WAITING;
static char test_message[NETWORK_TEXT_SIZE] = "Connect an Ethernet cable to start";
static time_t test_started;

static void advance_test(network_snapshot_t *snapshot);
static int read_lease_address(const char *name, char *address, size_t size);

static time_t monotonic_seconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec;
}

static int run_command(char * const argv[])
{
    pid_t child;
    int status;

    child = fork();
    if(child < 0) return -1;
    if(child == 0) {
        execvp(argv[0], argv);
        _exit(127);
    }
    do {
        if(waitpid(child, &status, 0) < 0) {
            if(errno == EINTR) continue;
            return -1;
        }
        break;
    } while(1);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static int parse_static_address(const char *value, char *ip,
                                size_t ip_size, int *prefix)
{
    const char *slash;
    char prefix_text[4];
    struct in_addr parsed;
    long parsed_prefix;
    char *end;
    size_t ip_length;

    if(value == NULL || ip == NULL || ip_size == 0 || prefix == NULL)
        return -1;
    slash = strchr(value, '/');
    if(slash == NULL) {
        /* A bare address is convenient for the common direct-link test and
         * uses the usual /24 mask. */
        ip_length = strlen(value);
    }
    else {
        if(slash == value) return -1;
        ip_length = (size_t)(slash - value);
    }
    if(ip_length >= ip_size || ip_length >= INET_ADDRSTRLEN)
        return -1;
    memcpy(ip, value, ip_length);
    ip[ip_length] = '\0';
    if(inet_pton(AF_INET, ip, &parsed) != 1) return -1;

    if(slash == NULL) {
        parsed_prefix = 24;
    }
    else {
        if(strlen(slash + 1) == 0 || strlen(slash + 1) >= sizeof(prefix_text))
            return -1;
        snprintf(prefix_text, sizeof(prefix_text), "%s", slash + 1);
        errno = 0;
        parsed_prefix = strtol(prefix_text, &end, 10);
        if(errno != 0 || end == prefix_text || *end != '\0' ||
           parsed_prefix < 0 || parsed_prefix > 32)
            return -1;
    }
    *prefix = (int)parsed_prefix;
    return 0;
}

static void copy_text(char * destination, size_t destination_size,
                      const char * source)
{
    if(destination_size == 0) return;
    if(source == NULL) source = "";
    snprintf(destination, destination_size, "%s", source);
}

static int read_text(const char * path, char * value, size_t value_size)
{
    FILE * file;
    size_t length;

    if(value_size == 0) return -1;
    value[0] = '\0';
    file = fopen(path, "r");
    if(file == NULL) return -1;
    if(fgets(value, (int)value_size, file) == NULL) {
        fclose(file);
        return -1;
    }
    fclose(file);

    length = strlen(value);
    while(length > 0 && isspace((unsigned char)value[length - 1])) {
        value[--length] = '\0';
    }
    return 0;
}

static long long read_number(const char * path)
{
    char text[64];
    char * end;
    long long value;

    if(read_text(path, text, sizeof(text)) != 0) return -1;
    errno = 0;
    value = strtoll(text, &end, 10);
    if(errno != 0 || end == text) return -1;
    return value;
}

static int is_virtual_name(const char * name)
{
    static const char * const prefixes[] = {
        "lo", "wl", "wwan", "wlan", "veth", "docker", "br-", "virbr",
        "tun", "tap", "bond", "dummy", "sit", "can"
    };
    size_t index;

    for(index = 0; index < sizeof(prefixes) / sizeof(prefixes[0]); ++index) {
        size_t length = strlen(prefixes[index]);
        if(strncmp(name, prefixes[index], length) == 0) return 1;
    }
    return 0;
}

static int looks_like_wired_name(const char * name)
{
    return strncmp(name, "eth", 3) == 0 || strncmp(name, "en", 2) == 0 ||
           strncmp(name, "usb", 3) == 0;
}

static int is_physical_interface(const char * name)
{
    char path[256];

    if(is_virtual_name(name)) return 0;
    snprintf(path, sizeof(path), "%s/%s/device", SYS_NET_PATH, name);
    if(access(path, F_OK) == 0) return 1;
    /* Some board kernels omit the device symlink.  Keep conventional wired
     * names while still filtering common virtual and wireless interfaces. */
    return looks_like_wired_name(name);
}

static void read_gateway(const char * interface_name, char * gateway,
                         size_t gateway_size)
{
    FILE * file;
    char line[256];
    char name[64];
    unsigned int destination;
    unsigned int route_gateway;
    unsigned int flags;

    if(gateway_size == 0) return;
    gateway[0] = '\0';
    file = fopen(PROC_ROUTE_PATH, "r");
    if(file == NULL) return;

    if(fgets(line, sizeof(line), file) == NULL) {
        fclose(file);
        return;
    }
    while(fgets(line, sizeof(line), file) != NULL) {
        int fields = sscanf(line, "%63s %x %x %x", name, &destination,
                            &route_gateway, &flags);
        if(fields != 4 || strcmp(name, interface_name) != 0 || destination != 0)
            continue;
        if((flags & 0x2U) == 0 || route_gateway == 0) continue;
        snprintf(gateway, gateway_size, "%u.%u.%u.%u",
                 route_gateway & 0xffU, (route_gateway >> 8) & 0xffU,
                 (route_gateway >> 16) & 0xffU, (route_gateway >> 24) & 0xffU);
        break;
    }
    fclose(file);
}

static int interface_index(const network_snapshot_t * snapshot, const char * name)
{
    int index;
    for(index = 0; index < snapshot->interface_count; ++index) {
        if(strcmp(snapshot->interfaces[index].name, name) == 0) return index;
    }
    return -1;
}

static const network_interface_t *find_configured_interface(
    const network_snapshot_t * snapshot)
{
    const char *configured = getenv("APP_NETWORK_INTERFACE");
    int index;

    if(snapshot == NULL) return NULL;
    if(configured == NULL || configured[0] == '\0')
        configured = DEFAULT_NETWORK_INTERFACE;
    for(index = 0; index < snapshot->interface_count; ++index) {
        const network_interface_t *interface = &snapshot->interfaces[index];
        if(configured != NULL && configured[0] != '\0' &&
           strcmp(configured, interface->name) != 0)
            continue;
        if(interface->carrier && interface->admin_up) return interface;
    }
    return NULL;
}

static void read_addresses(network_snapshot_t * snapshot)
{
    struct ifaddrs * addresses = NULL;
    struct ifaddrs * current;

    if(getifaddrs(&addresses) != 0) return;
    for(current = addresses; current != NULL; current = current->ifa_next) {
        int index;
        char address[INET_ADDRSTRLEN];
        struct sockaddr_in * ipv4;

        if(current->ifa_name == NULL || current->ifa_addr == NULL ||
           current->ifa_addr->sa_family != AF_INET)
            continue;
        index = interface_index(snapshot, current->ifa_name);
        if(index < 0) continue;
        ipv4 = (struct sockaddr_in *)current->ifa_addr;
        /* Prefer the DHCP address when the permanent PC fallback is also set. */
        char leased[INET_ADDRSTRLEN];
        struct in_addr preferred;
        int is_lease = read_lease_address(current->ifa_name, leased, sizeof(leased)) &&
                       inet_pton(AF_INET, leased, &preferred) == 1 &&
                       preferred.s_addr == ipv4->sin_addr.s_addr;
        if(snapshot->interfaces[index].ipv4[0] != '\0' && !is_lease) continue;
        if(ipv4->sin_addr.s_addr == INADDR_ANY) continue;
        if(current->ifa_netmask != NULL)
            inet_ntop(AF_INET, &((struct sockaddr_in *)current->ifa_netmask)->sin_addr,
                      snapshot->interfaces[index].netmask, sizeof(snapshot->interfaces[index].netmask));
        if(inet_ntop(AF_INET, &ipv4->sin_addr, address, sizeof(address)) != NULL)
            copy_text(snapshot->interfaces[index].ipv4,
                      sizeof(snapshot->interfaces[index].ipv4), address);
    }
    freeifaddrs(addresses);
}

static void update_interface(network_interface_t * interface)
{
    char path[256];
    long long value;

    snprintf(path, sizeof(path), "%s/%s/address", SYS_NET_PATH, interface->name);
    if(read_text(path, interface->mac, sizeof(interface->mac)) != 0)
        copy_text(interface->mac, sizeof(interface->mac), "--");

    snprintf(path, sizeof(path), "%s/%s/operstate", SYS_NET_PATH,
             interface->name);
    if(read_text(path, interface->operstate, sizeof(interface->operstate)) != 0)
        copy_text(interface->operstate, sizeof(interface->operstate), "unknown");

    snprintf(path, sizeof(path), "%s/%s/carrier", SYS_NET_PATH, interface->name);
    value = read_number(path);
    interface->carrier = value >= 0 ? value != 0 :
                                      strcmp(interface->operstate, "up") == 0;

    snprintf(path, sizeof(path), "%s/%s/speed", SYS_NET_PATH, interface->name);
    value = read_number(path);
    interface->speed_mbps = value > 0 && value < 1000000 ? (int)value : -1;

    snprintf(path, sizeof(path), "%s/%s/duplex", SYS_NET_PATH, interface->name);
    if(read_text(path, interface->duplex, sizeof(interface->duplex)) != 0)
        copy_text(interface->duplex, sizeof(interface->duplex), "unknown");

    snprintf(path, sizeof(path), "%s/%s/statistics/rx_bytes", SYS_NET_PATH,
             interface->name);
    value = read_number(path);
    interface->rx_bytes = value >= 0 ? (uint64_t)value : 0;
    snprintf(path, sizeof(path), "%s/%s/statistics/tx_bytes", SYS_NET_PATH,
             interface->name);
    value = read_number(path);
    interface->tx_bytes = value >= 0 ? (uint64_t)value : 0;

    read_gateway(interface->name, interface->gateway, sizeof(interface->gateway));
}

int network_backend_read(network_snapshot_t * snapshot)
{
    DIR * directory;
    struct dirent * entry;
    uint32_t previous_sequence;

    if(snapshot == NULL) return -1;
    previous_sequence = snapshot->sequence;
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->sequence = previous_sequence + 1U;

    directory = opendir(SYS_NET_PATH);
    if(directory == NULL) {
        copy_text(snapshot->message, sizeof(snapshot->message),
                  "Cannot read wired interfaces");
        return -1;
    }

    while((entry = readdir(directory)) != NULL &&
          snapshot->interface_count < NETWORK_MAX_INTERFACES) {
        network_interface_t * interface;
        struct ifaddrs * addresses = NULL;
        struct ifaddrs * current;

        if(entry->d_name[0] == '.' || !is_physical_interface(entry->d_name))
            continue;
        interface = &snapshot->interfaces[snapshot->interface_count++];
        memset(interface, 0, sizeof(*interface));
        copy_text(interface->name, sizeof(interface->name), entry->d_name);
        interface->speed_mbps = -1;
        update_interface(interface);

        if(getifaddrs(&addresses) == 0) {
            for(current = addresses; current != NULL; current = current->ifa_next) {
                if(current->ifa_name != NULL &&
                   strcmp(current->ifa_name, interface->name) == 0) {
                    interface->admin_up = (current->ifa_flags & IFF_UP) != 0;
                    break;
                }
            }
            freeifaddrs(addresses);
        }
    }
    closedir(directory);

    read_addresses(snapshot);
    snapshot->online_count = 0;
    {
        int index;
        for(index = 0; index < snapshot->interface_count; ++index) {
            network_interface_t * interface = &snapshot->interfaces[index];
            if(interface->carrier && interface->admin_up && interface->ipv4[0] != '\0')
                snapshot->online_count++;
        }
    }

    advance_test(snapshot);
    snapshot->test_state = test_state;
    copy_text(snapshot->message, sizeof(snapshot->message), test_message);
    return snapshot->interface_count > 0 ? 0 : -1;
}

static const char *setting(const char *name, const char *fallback)
{
    const char *value = getenv(name);
    return value != NULL && value[0] != '\0' ? value : fallback;
}

static int address_matches(const char *name, const char *expected)
{
    struct ifaddrs *addresses, *current;
    int found = 0;
    if(getifaddrs(&addresses) != 0) return 0;
    for(current = addresses; current != NULL; current = current->ifa_next) {
        char ip[INET_ADDRSTRLEN];
        if(current->ifa_name == NULL || strcmp(current->ifa_name, name) != 0 ||
           current->ifa_addr == NULL || current->ifa_addr->sa_family != AF_INET)
            continue;
        struct sockaddr_in *addr = (struct sockaddr_in *)current->ifa_addr;
        if(addr->sin_addr.s_addr == INADDR_ANY) continue;
        if(inet_ntop(AF_INET, &addr->sin_addr, ip, sizeof(ip)) != NULL &&
           (expected == NULL || strcmp(ip, expected) == 0)) found = 1;
    }
    freeifaddrs(addresses);
    return found;
}

/* networkd owns DHCP, routes and DNS. Its runtime lease must agree with a
 * current address on this interface; an arbitrary/static IPv4 is not DHCP OK.
 * These files are runtime state, never written by the application. */
static int read_lease_address(const char *name, char *address, size_t size)
{
    char path[256], line[512], lease_ip[INET_ADDRSTRLEN] = "";
    struct in_addr parsed;
    int has_server = 0;
    unsigned int index = if_nametoindex(name);
    if(index == 0) return 0;
    snprintf(path, sizeof(path), "%s/leases/%u", NETWORKD_STATE_DIR, index);
    FILE *file = fopen(path, "r");
    if(file == NULL) return 0;
    while(fgets(line, sizeof(line), file) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if(strncmp(line, "ADDRESS=", 8) == 0 &&
           inet_pton(AF_INET, line + 8, &parsed) == 1 && parsed.s_addr != INADDR_ANY)
            copy_text(lease_ip, sizeof(lease_ip), line + 8);
        if(strncmp(line, "SERVER_ADDRESS=", 15) == 0 &&
           inet_pton(AF_INET, line + 15, &parsed) == 1 && parsed.s_addr != INADDR_ANY)
            has_server = 1;
    }
    fclose(file);
    if(!has_server || lease_ip[0] == '\0') return 0;
    copy_text(address, size, lease_ip);
    return 1;
}

static int networkd_has_lease(const char *name)
{
    char address[INET_ADDRSTRLEN];
    return read_lease_address(name, address, sizeof(address)) &&
           address_matches(name, address);
}

static void report_stage(int fd, network_test_state_t stage)
{
    /* A single small write is atomic; the parent reads without blocking. */
    ssize_t written;
    do {
        written = write(fd, &stage, sizeof(stage));
    } while(written < 0 && errno == EINTR);
    if(written != (ssize_t)sizeof(stage)) _exit(26);
}

/* This entire sequence runs in a child, never in the LVGL event loop.
 * Exit codes distinguish DHCP success, ping success and each failure. */
static int run_test(const char *name, int fd)
{
    char ip[INET_ADDRSTRLEN];
    int prefix, result;
    struct in_addr pc;
    const char *pc_ip = setting("APP_NETWORK_PC_ADDRESS", "192.168.4.101");
    char *service[] = { "systemctl", "is-active", "--quiet", "systemd-networkd", NULL };
    char *ping[] = { "ping", "-n", "-I", (char *)name,
                    "-c", "3", "-W", "1", "-w", "5", (char *)pc_ip, NULL };
    if(run_command(service) != 0) return 22;
    time_t deadline = monotonic_seconds() + NETWORK_DHCP_WAIT_SECONDS;
    do {
        if(networkd_has_lease(name)) return 0;
        usleep(200000);
    } while(monotonic_seconds() < deadline);

    report_stage(fd, NETWORK_TEST_STATIC);
    if(parse_static_address(setting("APP_NETWORK_STATIC_ADDRESS", DEFAULT_STATIC_ADDRESS),
                            ip, sizeof(ip), &prefix) != 0 ||
       inet_pton(AF_INET, pc_ip, &pc) != 1 || strcmp(ip, pc_ip) == 0)
        return 23;
    /* Pinging a local address is not a PC connectivity test. */
    struct ifaddrs *addresses, *current;
    if(getifaddrs(&addresses) != 0) return 23;
    int local_target = 0;
    for(current = addresses; current != NULL; current = current->ifa_next) {
        if(current->ifa_addr && current->ifa_addr->sa_family == AF_INET &&
           ((struct sockaddr_in *)current->ifa_addr)->sin_addr.s_addr == pc.s_addr)
            local_target = 1;
    }
    freeifaddrs(addresses);
    if(local_target) return 23;
    /* networkd's installed drop-in owns this fallback address as well. Never
     * flush addresses/routes or start a second DHCP client to make it appear. */
    if(!address_matches(name, ip)) return 24;
    report_stage(fd, NETWORK_TEST_PING);
    result = run_command(ping);
    return result == 0 ? 10 : result == 1 ? 11 : 25;
}

static void cancel_test(void)
{
    if(test_pid > 0) {
        /* Stop only this app's worker and command children, never networkd. */
        kill(-test_pid, SIGKILL);
        while(waitpid(test_pid, NULL, 0) < 0 && errno == EINTR) {}
        test_pid = -1;
    }
    if(progress_fd >= 0) close(progress_fd);
    progress_fd = -1;
}

static void start_test(const network_interface_t *interface)
{
    int pipefd[2];
    test_state = NETWORK_TEST_FAILED;
    copy_text(test_message, sizeof(test_message), "Cannot start network test");
    if(pipe(pipefd) != 0) return;
    if(fcntl(pipefd[0], F_SETFL, O_NONBLOCK) < 0 ||
       fcntl(pipefd[1], F_SETFD, FD_CLOEXEC) < 0) {
        close(pipefd[0]); close(pipefd[1]); return;
    }
    test_pid = fork();
    if(test_pid == 0) {
        close(pipefd[0]);
        if(setpgid(0, 0) != 0) _exit(26);
        _exit(run_test(interface->name, pipefd[1]));
    }
    close(pipefd[1]);
    if(test_pid < 0) { close(pipefd[0]); return; }
    (void)setpgid(test_pid, test_pid);
    progress_fd = pipefd[0];
    test_started = monotonic_seconds();
    test_state = NETWORK_TEST_DHCP;
    copy_text(tested_interface, sizeof(tested_interface), interface->name);
    tested_index = if_nametoindex(interface->name);
    tested_address[0] = '\0';
    snprintf(test_message, sizeof(test_message), "Waiting for system DHCP on %s...", interface->name);
}

static void advance_test(network_snapshot_t *snapshot)
{
    const network_interface_t *interface = find_configured_interface(snapshot);
    if(interface == NULL) {
        cancel_test();
        tested_index = 0;
        test_state = NETWORK_TEST_WAITING;
        copy_text(test_message, sizeof(test_message), "Waiting for enabled wired interface and cable");
        return;
    }
    unsigned int index = if_nametoindex(interface->name);
    if(index != tested_index || strcmp(interface->name, tested_interface) != 0) {
        cancel_test();
        start_test(interface);
        return;
    }
    if(test_pid <= 0) {
        int leased = networkd_has_lease(interface->name);
        if((test_state == NETWORK_TEST_DHCP_OK && !leased) ||
           ((test_state == NETWORK_TEST_PC_OK || completed_code == 11 ||
             completed_code == 24 || completed_code == 25) && leased)) {
            start_test(interface);
            return;
        }
        if((test_state == NETWORK_TEST_DHCP_OK || test_state == NETWORK_TEST_PC_OK) &&
           strcmp(interface->ipv4, tested_address) != 0) start_test(interface);
        return;
    }
    network_test_state_t stage;
    while(read(progress_fd, &stage, sizeof(stage)) == sizeof(stage)) {
        test_state = stage;
        snprintf(test_message, sizeof(test_message), "%s",
                 stage == NETWORK_TEST_STATIC ? "No DHCP lease yet; checking PC fallback address..." :
                                                "Static IPv4 ready; testing PC through wired port...");
    }
    int status;
    pid_t finished = waitpid(test_pid, &status, WNOHANG);
    if(finished == 0) {
        if(monotonic_seconds() - test_started > 60) {
            cancel_test();
            test_state = NETWORK_TEST_FAILED;
            copy_text(test_message, sizeof(test_message), "Network test timed out; press Test again");
        }
        return;
    }
    if(finished < 0 && errno == EINTR) return;
    /* Kill any remaining helper descendants before releasing the group. */
    kill(-test_pid, SIGKILL);
    test_pid = -1;
    close(progress_fd); progress_fd = -1;
    /* networkd may have updated addresses after this poll began. */
    int selected = interface_index(snapshot, interface->name);
    if(selected >= 0) {
        snapshot->interfaces[selected].ipv4[0] = '\0';
        snapshot->interfaces[selected].netmask[0] = '\0';
        read_addresses(snapshot);
        read_gateway(interface->name, snapshot->interfaces[selected].gateway,
                     sizeof(snapshot->interfaces[selected].gateway));
    }
    int code = finished > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : 26;
    completed_code = code;
    test_state = NETWORK_TEST_FAILED;
    /* DHCP may have completed while the PC ping was running. Prefer the
     * current lease before publishing PC PASS (which starts speed testing). */
    if((code == 0 || code == 10) && networkd_has_lease(interface->name)) {
        test_state = NETWORK_TEST_DHCP_OK;
        copy_text(test_message, sizeof(test_message), "System DHCP lease active; Internet access not tested");
    }
    else if(code == 10 && interface->ipv4[0] != '\0') {
        test_state = NETWORK_TEST_PC_OK;
        snprintf(test_message, sizeof(test_message), "PC %s replied through %s",
                 setting("APP_NETWORK_PC_ADDRESS", "192.168.4.101"), interface->name);
    }
    else {
        const char *message = code == 11 ? "PC did not reply; check PC IP, cable and ICMP firewall" :
                              code == 0 ? "System DHCP lease disappeared; press Test again" :
                              code == 22 ? "systemd-networkd is not active, or systemctl is unavailable" :
                              code == 23 ? "Invalid static/PC address, or PC address belongs to this device" :
                              code == 24 ? "PC fallback address missing; install the networkd PC-test drop-in" :
                              code == 25 ? "Ping command failed; check ping support and permissions" :
                                           "Network test interrupted or address disappeared";
        copy_text(test_message, sizeof(test_message), message);
    }
    copy_text(tested_address, sizeof(tested_address), interface->ipv4);
}

int network_backend_test(network_snapshot_t *snapshot, char *result, size_t result_size)
{
    if(snapshot == NULL || result == NULL || result_size == 0) return -1;
    /* Reads also detect insertion/reconnection and start a test automatically. */
    if(test_pid <= 0) tested_index = 0;
    network_backend_read(snapshot);
    copy_text(result, result_size, snapshot->message);
    return snapshot->test_state == NETWORK_TEST_FAILED ? -1 : 1;
}

void network_backend_shutdown(void)
{
    cancel_test();
}
