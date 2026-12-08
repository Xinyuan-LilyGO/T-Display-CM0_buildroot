#ifndef APP_LORA_BACKEND_H
#define APP_LORA_BACKEND_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LORA_STATE_OFFLINE = 0,
    LORA_STATE_READY,
    LORA_STATE_SENDING,
    LORA_STATE_RECEIVING,
    LORA_STATE_ERROR
} lora_state_t;

typedef struct {
    float frequency_mhz;
    float bandwidth_khz;
    uint8_t spreading_factor;
    uint8_t coding_rate;
    int8_t power_dbm;
} lora_config_t;

typedef struct {
    lora_state_t state;
    bool configured;
    int last_error;
    uint32_t tx_count;
    uint32_t rx_count;
    float rssi_dbm;
    float snr_db;
    char last_tx[64];
    char last_rx[128];
    char message[128];
} lora_snapshot_t;

int lora_backend_init(const lora_config_t * config);
void lora_backend_deinit(void);
int lora_backend_apply_config(const lora_config_t * config);
int lora_backend_send(const char * payload);
int lora_backend_cancel_send(void);
int lora_backend_start_receive(void);
int lora_backend_stop_receive(void);
void lora_backend_poll(void);
/* Sleep until an IRQ, active radio status check, or UI deadline, then process work.
 * Call on the same thread as lora_backend_poll / LVGL. */
void lora_backend_wait(uint32_t timeout_ms);
void lora_backend_get_snapshot(lora_snapshot_t * snapshot);

#ifdef __cplusplus
}
#endif

#endif
