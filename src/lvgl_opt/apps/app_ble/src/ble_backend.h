#ifndef BLE_BACKEND_H
#define BLE_BACKEND_H

#include "ble_codec.h"

typedef struct ble_backend ble_backend_t;
typedef struct {
    bool busy;
    bool active;
    bool subscribed;
    bool sending;
    bool error;
    uint64_t tx_bytes;
    uint64_t rx_bytes;
    uint64_t dropped_events;
    char adapter[64];
    char message[256];
} ble_status_t;

typedef struct {
    bool tx;
    size_t size;
    uint8_t data[BLE_MAX_PAYLOAD];
} ble_event_t;

ble_backend_t * ble_backend_create(void);
void ble_backend_destroy(ble_backend_t * backend);
bool ble_backend_start(ble_backend_t * backend);
void ble_backend_stop(ble_backend_t * backend);
bool ble_backend_send(ble_backend_t * backend, const uint8_t * data, size_t size);
void ble_backend_snapshot(ble_backend_t * backend, ble_status_t * status);
bool ble_backend_poll(ble_backend_t * backend, ble_event_t * event);

#endif
