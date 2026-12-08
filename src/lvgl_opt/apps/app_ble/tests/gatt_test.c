#include "ble_gatt.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned int received_count, subscribed_count, released_count;
static size_t received_size;
static uint8_t received_data[BLE_MAX_PAYLOAD];

static void received(void * user, const uint8_t * data, size_t size)
{
    (void)user;
    ++received_count;
    received_size = size;
    if(size) memcpy(received_data, data, size);
}
static void subscribed(void * user, bool enabled) { (void)user; (void)enabled; ++subscribed_count; }
static void released(void * user) { (void)user; ++released_count; }

static DBusMessage * call(const char * path, const char * interface, const char * method)
{
    DBusMessage * request = dbus_message_new_method_call(":1.99", path, interface, method);
    assert(request);
    dbus_message_set_serial(request, 1);
    return request;
}

static DBusMessage * invoke(ble_gatt_t * gatt, DBusMessage * request, const char * error, const char * signature)
{
    DBusMessage * reply = ble_gatt_reply(gatt, request);
    assert(reply);
    if(error) assert(dbus_message_is_error(reply, error));
    else assert(dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_METHOD_RETURN && dbus_message_has_signature(reply, signature));
    /* Every reply must also survive wire serialization and decoding. */
    char * wire;
    int size;
    dbus_message_set_serial(reply, 2);
    assert(dbus_message_marshal(reply, &wire, &size));
    DBusMessage * decoded = dbus_message_demarshal(wire, size, NULL);
    assert(decoded);
    dbus_message_unref(decoded);
    dbus_free(wire);
    dbus_message_unref(request);
    return reply;
}

static void add_options(DBusMessageIter * root, dbus_uint16_t offset, bool prepare, bool bad_type)
{
    DBusMessageIter options, entry, variant;
    const char * name = "offset";
    dbus_message_iter_open_container(root, DBUS_TYPE_ARRAY, "{sv}", &options);
    dbus_message_iter_open_container(&options, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, bad_type ? "s" : "q", &variant);
    if(bad_type) dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &name);
    else dbus_message_iter_append_basic(&variant, DBUS_TYPE_UINT16, &offset);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(&options, &entry);
    if(prepare) {
        name = "prepare-authorize";
        dbus_bool_t value = TRUE;
        dbus_message_iter_open_container(&options, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
        dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "b", &variant);
        dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &value);
        dbus_message_iter_close_container(&entry, &variant);
        dbus_message_iter_close_container(&options, &entry);
    }
    dbus_message_iter_close_container(root, &options);
}

static DBusMessage * write_call(const char * path, size_t size, dbus_uint16_t offset, bool prepare, bool bad_type)
{
    DBusMessage * request = call(path, BLE_GATT_CHAR, "WriteValue");
    DBusMessageIter root, array;
    uint8_t data[BLE_MAX_PAYLOAD + 1];
    for(size_t i = 0; i < sizeof(data); ++i) data[i] = (uint8_t)i;
    const uint8_t * pointer = data;
    dbus_message_iter_init_append(request, &root);
    dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "y", &array);
    if(size) dbus_message_iter_append_fixed_array(&array, DBUS_TYPE_BYTE, &pointer, (int)size);
    dbus_message_iter_close_container(&root, &array);
    add_options(&root, offset, prepare, bad_type);
    return request;
}

int main(void)
{
    ble_gatt_t gatt = { .received = received, .subscription = subscribed, .released = released };
    DBusMessage * reply = invoke(&gatt, call(BLE_APP_PATH, BLE_OBJECT_MANAGER, "GetManagedObjects"), NULL, "a{oa{sa{sv}}}");
    DBusMessageIter root, objects;
    dbus_message_iter_init(reply, &root);
    dbus_message_iter_recurse(&root, &objects);
    int object_count = 0;
    while(dbus_message_iter_get_arg_type(&objects) != DBUS_TYPE_INVALID) {
        ++object_count;
        dbus_message_iter_next(&objects);
    }
    assert(object_count == 3);
    dbus_message_unref(reply);

    const char * paths[] = { BLE_SERVICE_PATH, BLE_RX_PATH, BLE_TX_PATH, BLE_ADV_PATH };
    const char * interfaces[] = { BLE_GATT_SERVICE, BLE_GATT_CHAR, BLE_GATT_CHAR, BLE_ADV };
    const char * names[] = { "UUID", "Flags", "Notifying", "ServiceUUIDs" };
    for(size_t i = 0; i < 4; ++i) {
        DBusMessage * request = call(paths[i], DBUS_INTERFACE_PROPERTIES, "GetAll");
        dbus_message_append_args(request, DBUS_TYPE_STRING, &interfaces[i], DBUS_TYPE_INVALID);
        dbus_message_unref(invoke(&gatt, request, NULL, "a{sv}"));
        request = call(paths[i], DBUS_INTERFACE_PROPERTIES, "Get");
        dbus_message_append_args(request, DBUS_TYPE_STRING, &interfaces[i], DBUS_TYPE_STRING, &names[i], DBUS_TYPE_INVALID);
        dbus_message_unref(invoke(&gatt, request, NULL, "v"));
    }
    dbus_message_unref(invoke(&gatt, write_call(BLE_RX_PATH, 4, 0, false, false), "org.bluez.Error.NotReady", NULL));
    assert(received_count == 0);
    gatt.enabled = true;
    dbus_message_unref(invoke(&gatt, write_call(BLE_RX_PATH, BLE_MAX_PAYLOAD, 0, false, false), NULL, ""));
    assert(received_count == 1 && received_size == BLE_MAX_PAYLOAD);
    for(size_t i = 0; i < received_size; ++i) assert(received_data[i] == (uint8_t)i);
    dbus_message_unref(invoke(&gatt, write_call(BLE_RX_PATH, 0, 0, false, false), NULL, ""));
    assert(received_count == 2 && received_size == 0);
    dbus_message_unref(invoke(&gatt, write_call(BLE_RX_PATH, BLE_MAX_PAYLOAD + 1, 0, false, false), "org.bluez.Error.InvalidValueLength", NULL));
    dbus_message_unref(invoke(&gatt, write_call(BLE_RX_PATH, 4, 1, false, false), "org.bluez.Error.InvalidOffset", NULL));
    dbus_message_unref(invoke(&gatt, write_call(BLE_RX_PATH, 4, 0, true, false), "org.bluez.Error.NotSupported", NULL));
    dbus_message_unref(invoke(&gatt, write_call(BLE_RX_PATH, 4, 0, false, true), DBUS_ERROR_INVALID_ARGS, NULL));
    dbus_message_unref(invoke(&gatt, write_call(BLE_TX_PATH, 4, 0, false, false), "org.bluez.Error.NotPermitted", NULL));
    dbus_message_unref(invoke(&gatt, call(BLE_RX_PATH, BLE_GATT_CHAR, "WriteValue"), DBUS_ERROR_INVALID_ARGS, NULL));
    assert(received_count == 2);

    uint8_t data[21];
    memset(data, 0xAA, sizeof(data));
    assert(!ble_gatt_value_signal(&gatt, data, 20));
    dbus_message_unref(invoke(&gatt, call(BLE_RX_PATH, BLE_GATT_CHAR, "StartNotify"), "org.bluez.Error.NotPermitted", NULL));
    dbus_message_unref(invoke(&gatt, call(BLE_TX_PATH, BLE_GATT_CHAR, "StartNotify"), NULL, ""));
    assert(gatt.notifying && subscribed_count == 1);
    dbus_message_unref(invoke(&gatt, call(BLE_TX_PATH, BLE_GATT_CHAR, "StartNotify"), "org.bluez.Error.InProgress", NULL));
    assert(!ble_gatt_value_signal(&gatt, data, 21));
    reply = ble_gatt_value_signal(&gatt, data, 20);
    assert(reply && dbus_message_has_signature(reply, "sa{sv}as"));
    assert(gatt.value_size == 20 && memcmp(gatt.value, data, 20) == 0);
    dbus_message_unref(reply);
    for(dbus_uint16_t offset = 0; offset <= 21; ++offset) {
        DBusMessage * request = call(BLE_TX_PATH, BLE_GATT_CHAR, "ReadValue");
        dbus_message_iter_init_append(request, &root);
        add_options(&root, offset, false, false);
        reply = invoke(&gatt, request, offset > 20 ? "org.bluez.Error.InvalidOffset" : NULL, "ay");
        if(offset <= 20) {
            DBusMessageIter array;
            const uint8_t * value;
            int length;
            dbus_message_iter_init(reply, &root);
            dbus_message_iter_recurse(&root, &array);
            dbus_message_iter_get_fixed_array(&array, &value, &length);
            assert(length == 20 - offset);
        }
        dbus_message_unref(reply);
    }
    dbus_message_unref(invoke(&gatt, call(BLE_TX_PATH, BLE_GATT_CHAR, "StopNotify"), NULL, ""));
    assert(!gatt.notifying && subscribed_count == 2 && !ble_gatt_value_signal(&gatt, data, 20));
    dbus_message_unref(invoke(&gatt, call(BLE_ADV_PATH, BLE_ADV, "Release"), NULL, ""));
    assert(released_count == 1);
    puts("BLE GATT protocol tests passed");
    return 0;
}
