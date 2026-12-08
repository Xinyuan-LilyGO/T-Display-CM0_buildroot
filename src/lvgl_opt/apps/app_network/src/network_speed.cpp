#include "network_speed.h"
#include "network_speed_json.h"
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <time.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static network_speed_result_t result = {0, -1, -1, "PC: run iperf3 -s (TCP 5201). Each direction: 5s."};
static pid_t child = -1;
static FILE *output;
static time_t started;
static bool reverse_test;
static char interface_name[32], source_ip[16], server_ip[16];
static unsigned int interface_id;

static time_t now_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

static void cleanup(void)
{
    if(child > 0) {
        kill(-child, SIGKILL);
        kill(child, SIGKILL);
        while(waitpid(child, NULL, 0) < 0 && errno == EINTR) {}
        child = -1;
    }
    if(output) fclose(output);
    output = NULL;
    result.busy = 0;
}

static void fail(const char *message)
{
    cleanup();
    snprintf(result.message, sizeof(result.message), "%s", message);
}

void network_speed_cancel(void)
{
    if(result.busy) fail("Speed test cancelled");
}

static void launch(void)
{
    output = tmpfile();
    if(!output) { fail("Cannot create speed test output file"); return; }
    child = fork();
    if(child == 0) {
        if(setpgid(0, 0) != 0) _exit(126);
        signal(SIGINT, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        struct rlimit limit = {1024 * 1024, 1024 * 1024};
        if(setrlimit(RLIMIT_FSIZE, &limit) != 0 ||
           dup2(fileno(output), STDOUT_FILENO) < 0 ||
           dup2(fileno(output), STDERR_FILENO) < 0) _exit(126);
        execlp("iperf3", "iperf3", "-c", server_ip, "-B", source_ip,
               "--bind-dev", interface_name, "-t", "5", "-J",
               "--connect-timeout", "3000", reverse_test ? "-R" : NULL,
               (char *)NULL);
        _exit(127);
    }
    if(child < 0) { fail("Cannot start speed test"); return; }
    (void)setpgid(child, child);
    started = now_seconds();
    result.busy = 1;
    snprintf(result.message, sizeof(result.message), "%s: %s (%s), 5s...",
             reverse_test ? "Download" : "Upload", server_ip, interface_name);
}

void network_speed_start(const network_snapshot_t *snapshot)
{
    if(result.busy || !snapshot) return;
    result.upload_mbps = result.download_mbps = -1;
    if(snapshot->test_state != NETWORK_TEST_PC_OK) {
        fail("Speed test requires PC PASS; unavailable in DHCP mode"); return;
    }
    const char *name = getenv("APP_NETWORK_INTERFACE");
    if(!name || !*name) name = "enu1u1";
    const char *server = getenv("APP_NETWORK_PC_ADDRESS");
    if(!server || !*server) server = "192.168.4.101";
    struct in_addr parsed;
    if(inet_pton(AF_INET, server, &parsed) != 1 ||
       parsed.s_addr == INADDR_ANY || parsed.s_addr == INADDR_BROADCAST ||
       (ntohl(parsed.s_addr) >> 24) == 127 || IN_MULTICAST(ntohl(parsed.s_addr))) {
        fail("Invalid PC IPv4 address"); return;
    }
    const network_interface_t *selected = NULL;
    for(int i = 0; i < snapshot->interface_count; ++i)
        if(strcmp(snapshot->interfaces[i].name, name) == 0) selected = &snapshot->interfaces[i];
    if(!selected || !selected->carrier || !selected->admin_up || !selected->ipv4[0]) {
        fail("Connect cable and configure wired IPv4 first"); return;
    }
    snprintf(interface_name, sizeof(interface_name), "%s", name);
    snprintf(server_ip, sizeof(server_ip), "%s", server);
    snprintf(source_ip, sizeof(source_ip), "%s", selected->ipv4);
    /* Prefer the address on the PC's subnet when DHCP and fallback coexist. */
    struct ifaddrs *addresses;
    if(getifaddrs(&addresses) != 0) { fail("Cannot read local IPv4 addresses"); return; }
    bool local = false;
    for(struct ifaddrs *it = addresses; it; it = it->ifa_next) {
        if(!it->ifa_addr || it->ifa_addr->sa_family != AF_INET) continue;
        auto addr = (struct sockaddr_in *)it->ifa_addr;
        if(addr->sin_addr.s_addr == parsed.s_addr) local = true;
        if(it->ifa_name && strcmp(it->ifa_name, name) == 0 && it->ifa_netmask) {
            auto mask = (struct sockaddr_in *)it->ifa_netmask;
            if((addr->sin_addr.s_addr & mask->sin_addr.s_addr) ==
               (parsed.s_addr & mask->sin_addr.s_addr))
                inet_ntop(AF_INET, &addr->sin_addr, source_ip, sizeof(source_ip));
        }
    }
    freeifaddrs(addresses);
    if(local) { fail("PC address belongs to this board; choose a remote PC"); return; }
    interface_id = if_nametoindex(interface_name);
    reverse_test = false;
    launch();
}

void network_speed_poll(const network_snapshot_t *snapshot)
{
    if(!result.busy) return;
    if(!snapshot || snapshot->test_state != NETWORK_TEST_PC_OK) {
        fail("Port status changed; speed test stopped (PC PASS required)"); return;
    }
    bool connected = false;
    for(int i = 0; snapshot && i < snapshot->interface_count; ++i) {
        const auto &iface = snapshot->interfaces[i];
        if(strcmp(iface.name, interface_name) == 0 && iface.carrier && iface.admin_up)
            connected = true;
    }
    if(!connected || if_nametoindex(interface_name) != interface_id) {
        fail("Cable disconnected or interface changed; test stopped"); return;
    }
    int status = 0;
    pid_t done = waitpid(child, &status, WNOHANG);
    if(done < 0 && errno == EINTR) return;
    if(done == 0) {
        if(now_seconds() - started >= 25) fail("Speed test timed out; check PC server and TCP 5201 firewall");
        return;
    }
    child = -1;
    if(done < 0 || !WIFEXITED(status)) { fail("Speed test interrupted"); return; }
    if(WEXITSTATUS(status) == 127) { fail("iperf3 not installed; enable BR2_PACKAGE_IPERF3"); return; }
    char buffer[65537], error[192];
    rewind(output);
    size_t length = fread(buffer, 1, sizeof(buffer) - 1, output);
    buffer[length] = '\0';
    double mbps;
    bool valid = parse_rate(buffer, &mbps, error, sizeof(error));
    if(!valid) { fail(error); return; }
    if(WEXITSTATUS(status) != 0) { fail("iperf3 failed; check PC server and firewall"); return; }
    cleanup();
    if(!reverse_test) {
        result.upload_mbps = mbps;
        reverse_test = true;
        launch();
    } else {
        result.download_mbps = mbps;
        snprintf(result.message, sizeof(result.message), "Complete: %s via %s", server_ip, interface_name);
    }
}

const network_speed_result_t *network_speed_result(void) { return &result; }
