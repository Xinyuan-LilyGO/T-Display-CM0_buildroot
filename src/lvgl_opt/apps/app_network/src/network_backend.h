#ifndef NETWORK_BACKEND_H
#define NETWORK_BACKEND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NETWORK_MAX_INTERFACES 8
#define NETWORK_TEXT_SIZE 128

typedef struct {
    char name[32];
    char mac[18];
    char ipv4[16];
    char gateway[16];
    char netmask[16];
    char operstate[16];
    char duplex[16];
    int carrier;
    int admin_up;
    int speed_mbps;
    uint64_t rx_bytes;
    uint64_t tx_bytes;
} network_interface_t;

typedef enum {
    NETWORK_TEST_WAITING,
    NETWORK_TEST_DHCP,
    NETWORK_TEST_STATIC,
    NETWORK_TEST_PING,
    NETWORK_TEST_DHCP_OK,
    NETWORK_TEST_PC_OK,
    NETWORK_TEST_FAILED
} network_test_state_t;

typedef struct {
    network_test_state_t test_state;
    uint32_t sequence;
    int interface_count;
    int online_count;
    network_interface_t interfaces[NETWORK_MAX_INTERFACES];
    char message[NETWORK_TEXT_SIZE];
} network_snapshot_t;

/* Read the physical wired interfaces exposed by the Linux kernel. */
int network_backend_read(network_snapshot_t * snapshot);

/* Observe networkd DHCP, then test its static fallback with a wired PC ping.
 * network_backend_read polls progress and automatically tests new links. */
int network_backend_test(network_snapshot_t * snapshot, char * result,
                         size_t result_size);

/* Stop app workers only. System network management remains running. */
void network_backend_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* NETWORK_BACKEND_H */
