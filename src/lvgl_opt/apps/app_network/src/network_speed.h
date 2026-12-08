#ifndef NETWORK_SPEED_H
#define NETWORK_SPEED_H
#include "network_backend.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    int busy;
    double upload_mbps;   /* -1 means no completed measurement. */
    double download_mbps;
    char message[192];
} network_speed_result_t;
void network_speed_start(const network_snapshot_t *snapshot);
void network_speed_poll(const network_snapshot_t *snapshot);
const network_speed_result_t *network_speed_result(void);
void network_speed_cancel(void);
#ifdef __cplusplus
}
#endif
#endif
