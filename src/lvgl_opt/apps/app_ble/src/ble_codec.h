#ifndef BLE_CODEC_H
#define BLE_CODEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BLE_MAX_PAYLOAD 512
#define BLE_NOTIFY_CHUNK 20
#define BLE_DEVICE_NAME "cm0Lite-BLE"
#define BLE_SERVICE_UUID "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
#define BLE_RX_UUID      "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
#define BLE_TX_UUID      "6e400003-b5a3-f393-e0a9-e50e24dcca9e"

/* Hex accepts pairs of digits, optionally separated by whitespace. */
bool ble_parse_payload(const char * text, bool hex, unsigned int newline,
                       uint8_t * data, size_t * size, char * error, size_t error_size);
/* Non-printable bytes are escaped in text mode, including embedded NUL. */
void ble_format_payload(const uint8_t * data, size_t size, bool hex,
                        char * output, size_t capacity);

#endif
