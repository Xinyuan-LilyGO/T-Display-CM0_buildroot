#ifndef GNSS_BACKEND_H
#define GNSS_BACKEND_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GNSS_STATE_DISCONNECTED,
    GNSS_STATE_IDLE,
    GNSS_STATE_LOCATING,
    GNSS_STATE_FIXED,
    GNSS_STATE_ERROR
} gnss_state_t;

typedef struct {
    double latitude;
    double longitude;
    double altitude_m;
    double accuracy_m;
    double speed_mps;
    double heading_deg;
    char utc_date[11];
    char utc_time[9];
    uint32_t sequence;
    int valid;
} gnss_fix_t;

typedef struct {
    gnss_state_t state;
    gnss_fix_t fix;
    char device[128];
    char message[128];
    int demo_mode;
} gnss_snapshot_t;

/* Pass NULL to use GNSS_UART_DEVICE or /dev/ttyACM0. */
int gnss_backend_init(const char * device_path);
void gnss_backend_deinit(void);
int gnss_backend_request_fix(void);
void gnss_backend_get_snapshot(gnss_snapshot_t * snapshot);

/* Public for lightweight parser tests and recorded modem playback. */
int gnss_backend_parse_xgps(const char * line, gnss_fix_t * fix);

#ifdef __cplusplus
}
#endif

#endif /* GNSS_BACKEND_H */
