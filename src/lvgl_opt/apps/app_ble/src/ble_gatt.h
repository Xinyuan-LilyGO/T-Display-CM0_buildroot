#ifndef BLE_GATT_H
#define BLE_GATT_H

#include "ble_codec.h"
#include <dbus/dbus.h>

#define BLE_APP_PATH "/com/lilygo/ble"
#define BLE_SERVICE_PATH BLE_APP_PATH "/service0"
#define BLE_RX_PATH BLE_SERVICE_PATH "/rx"
#define BLE_TX_PATH BLE_SERVICE_PATH "/tx"
#define BLE_ADV_PATH "/com/lilygo/advertisement"
#define BLE_GATT_SERVICE "org.bluez.GattService1"
#define BLE_GATT_CHAR "org.bluez.GattCharacteristic1"
#define BLE_ADV "org.bluez.LEAdvertisement1"
#define BLE_OBJECT_MANAGER "org.freedesktop.DBus.ObjectManager"

typedef struct {
    bool enabled;
    bool notifying;
    uint8_t value[BLE_NOTIFY_CHUNK];
    size_t value_size;
    void * user;
    void (*received)(void * user, const uint8_t * data, size_t size);
    void (*subscription)(void * user, bool enabled);
    void (*released)(void * user);
} ble_gatt_t;

/* Owned and called only by the Bluetooth worker. NULL means unhandled. */
DBusMessage * ble_gatt_reply(ble_gatt_t * gatt, DBusMessage * call);
DBusMessage * ble_gatt_value_signal(ble_gatt_t * gatt, const uint8_t * data, size_t size);
DBusMessage * ble_gatt_notifying_signal(const ble_gatt_t * gatt);

#endif
