#include "network_backend.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    network_snapshot_t snapshot = {0};
    if(argc != 2) return 2;
    atexit(network_backend_shutdown);
    int expected = atoi(argv[1]);
    for(int i = 0; i < 200; ++i) {
        network_backend_read(&snapshot);
        if(snapshot.test_state == NETWORK_TEST_DHCP_OK ||
           snapshot.test_state == NETWORK_TEST_PC_OK ||
           snapshot.test_state == NETWORK_TEST_FAILED) {
            printf("state=%d: %s\n", snapshot.test_state, snapshot.message);
            for(int j = 0; j < snapshot.interface_count; ++j)
                printf("%s IPv4=%s\n", snapshot.interfaces[j].name, snapshot.interfaces[j].ipv4);
            return (int)snapshot.test_state == expected ? 0 : 1;
        }
        usleep(100000);
    }
    fprintf(stderr, "No final result: %s\n", snapshot.message);
    return 1;
}
