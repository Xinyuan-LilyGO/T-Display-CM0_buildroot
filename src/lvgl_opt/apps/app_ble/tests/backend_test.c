#define _POSIX_C_SOURCE 200809L
#include "ble_backend.h"
#include "ble_gatt.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

/* Runs exclusively inside dbus-run-session. The fake BlueZ service exercises
 * the production worker and real D-Bus transport, without any radio hardware. */
static DBusConnection * bus;
static DBusMessage * registration;
static dbus_uint32_t query_serial;
static bool reject_advertising, stall_registration;
static char app_owner[128];
static uint8_t notifications[BLE_MAX_PAYLOAD];
static size_t notification_size;
static unsigned int notification_count;

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static void send_message(DBusMessage * message)
{
    assert(message && dbus_connection_send(bus, message, NULL));
    dbus_message_unref(message);
}

static DBusMessage * adapter_objects(DBusMessage * call)
{
    DBusMessage * reply = dbus_message_new_method_return(call);
    DBusMessageIter root, objects, object, interfaces;
    const char * path = "/org/bluez/hci0";
    const char * names[] = { "org.bluez.Adapter1", "org.bluez.GattManager1", "org.bluez.LEAdvertisingManager1" };
    dbus_message_iter_init_append(reply, &root);
    dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{oa{sa{sv}}}", &objects);
    dbus_message_iter_open_container(&objects, DBUS_TYPE_DICT_ENTRY, NULL, &object);
    dbus_message_iter_append_basic(&object, DBUS_TYPE_OBJECT_PATH, &path);
    dbus_message_iter_open_container(&object, DBUS_TYPE_ARRAY, "{sa{sv}}", &interfaces);
    for(size_t i = 0; i < 3; ++i) {
        DBusMessageIter entry, properties;
        dbus_message_iter_open_container(&interfaces, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &names[i]);
        dbus_message_iter_open_container(&entry, DBUS_TYPE_ARRAY, "{sv}", &properties);
        dbus_message_iter_close_container(&entry, &properties);
        dbus_message_iter_close_container(&interfaces, &entry);
    }
    dbus_message_iter_close_container(&object, &interfaces);
    dbus_message_iter_close_container(&objects, &object);
    dbus_message_iter_close_container(&root, &objects);
    return reply;
}

static void handle(DBusMessage * incoming)
{
    if(dbus_message_get_type(incoming) == DBUS_MESSAGE_TYPE_METHOD_RETURN &&
       query_serial && dbus_message_get_reply_serial(incoming) == query_serial) {
        assert(registration);
        bool app = dbus_message_is_method_call(registration, "org.bluez.GattManager1", "RegisterApplication");
        assert(dbus_message_has_signature(incoming, app ? "a{oa{sa{sv}}}" : "a{sv}"));
        send_message(!app && reject_advertising ? dbus_message_new_error(registration,
            "org.bluez.Error.NotSupported", "Test adapter cannot advertise") : dbus_message_new_method_return(registration));
        dbus_message_unref(registration);
        registration = NULL;
        query_serial = 0;
    }
    else if(dbus_message_is_method_call(incoming, BLE_OBJECT_MANAGER, "GetManagedObjects"))
        send_message(adapter_objects(incoming));
    else if(dbus_message_is_method_call(incoming, DBUS_INTERFACE_PROPERTIES, "Set"))
        send_message(dbus_message_new_method_return(incoming));
    else if(dbus_message_is_method_call(incoming, "org.bluez.GattManager1", "RegisterApplication") ||
            dbus_message_is_method_call(incoming, "org.bluez.LEAdvertisingManager1", "RegisterAdvertisement")) {
        assert(!registration && dbus_message_has_signature(incoming, "oa{sv}"));
        snprintf(app_owner, sizeof(app_owner), "%s", dbus_message_get_sender(incoming));
        assert(app_owner[0] == ':');
        registration = dbus_message_ref(incoming);
        if(stall_registration) return;
        bool app = dbus_message_is_method_call(incoming, "org.bluez.GattManager1", "RegisterApplication");
        DBusMessage * query = dbus_message_new_method_call(app_owner, app ? BLE_APP_PATH : BLE_ADV_PATH,
            app ? BLE_OBJECT_MANAGER : DBUS_INTERFACE_PROPERTIES, app ? "GetManagedObjects" : "GetAll");
        if(!app) {
            const char * iface_name = BLE_ADV;
            dbus_message_append_args(query, DBUS_TYPE_STRING, &iface_name, DBUS_TYPE_INVALID);
        }
        assert(dbus_connection_send(bus, query, &query_serial));
        dbus_message_unref(query);
    }
    else if(dbus_message_is_signal(incoming, DBUS_INTERFACE_PROPERTIES, "PropertiesChanged") &&
            dbus_message_has_path(incoming, BLE_TX_PATH)) {
        DBusMessageIter root, dict, entry, value, array;
        const char * key;
        dbus_message_iter_init(incoming, &root);
        dbus_message_iter_next(&root);
        dbus_message_iter_recurse(&root, &dict);
        dbus_message_iter_recurse(&dict, &entry);
        dbus_message_iter_get_basic(&entry, &key);
        if(strcmp(key, "Value") != 0) return;
        dbus_message_iter_next(&entry);
        dbus_message_iter_recurse(&entry, &value);
        dbus_message_iter_recurse(&value, &array);
        const uint8_t * data;
        int size;
        dbus_message_iter_get_fixed_array(&array, &data, &size);
        assert(size > 0 && size <= BLE_NOTIFY_CHUNK && notification_size + (size_t)size <= sizeof(notifications));
        memcpy(notifications + notification_size, data, (size_t)size);
        notification_size += (size_t)size;
        ++notification_count;
    }
    else assert(dbus_message_get_type(incoming) != DBUS_MESSAGE_TYPE_ERROR);
}

static void pump(void)
{
    assert(dbus_connection_read_write(bus, 5));
    DBusMessage * incoming;
    while((incoming = dbus_connection_pop_message(bus))) {
        handle(incoming);
        dbus_message_unref(incoming);
    }
}

static ble_status_t wait_state(ble_backend_t * backend, int kind)
{
    uint64_t deadline = now_ms() + 9000;
    ble_status_t state;
    do {
        pump();
        ble_backend_snapshot(backend, &state);
        if((kind == 0 && state.active && !state.busy) ||
           (kind == 1 && !state.active && !state.busy) ||
           (kind == 2 && state.subscribed) ||
           (kind == 3 && !state.sending && notification_size == BLE_MAX_PAYLOAD) ||
           (kind == 4 && !state.subscribed) ||
           (kind == 5 && state.rx_bytes == 70 * 4)) return state;
    } while(now_ms() < deadline);
    fprintf(stderr, "Timed out waiting for state %d: %s\n", kind, state.message);
    abort();
}

static void notify_method(const char * member)
{
    send_message(dbus_message_new_method_call(app_owner, BLE_TX_PATH, BLE_GATT_CHAR, member));
}

int main(void)
{
    const char * address = getenv("DBUS_SESSION_BUS_ADDRESS");
    if(!address || !getenv("BLE_TEST_PRIVATE_BUS")) {
        fputs("Run only through dbus-run-session with BLE_TEST_PRIVATE_BUS=1.\n", stderr);
        return 77;
    }
#ifdef _WIN32
    /* The independently built libdbus DLL can use a different C runtime. */
    SetEnvironmentVariableA("DBUS_SYSTEM_BUS_ADDRESS", address);
    _putenv_s("DBUS_SYSTEM_BUS_ADDRESS", address);
    _putenv_s("BLUETOOTH_INTERFACE", "hci0");
#else
    setenv("DBUS_SYSTEM_BUS_ADDRESS", address, 1);
    setenv("BLUETOOTH_INTERFACE", "hci0", 1);
#endif
    assert(dbus_threads_init_default());
    bus = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
    assert(bus);
    /* Check the fixture really reproduces the firmware's ownership denial.
     * Registration and transfers must still work through the unique bus name. */
    DBusError ownership_error;
    dbus_error_init(&ownership_error);
    assert(dbus_bus_request_name(bus, "com.lilygo.BLE", DBUS_NAME_FLAG_DO_NOT_QUEUE,
                                &ownership_error) == -1);
    assert(dbus_error_has_name(&ownership_error, DBUS_ERROR_ACCESS_DENIED));
    dbus_error_free(&ownership_error);
    assert(dbus_bus_request_name(bus, "org.bluez", DBUS_NAME_FLAG_DO_NOT_QUEUE, NULL) == DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER);
    dbus_bus_add_match(bus, "type='signal',interface='org.freedesktop.DBus.Properties',path='/com/lilygo/ble/service0/tx'", NULL);
    ble_backend_t * backend = ble_backend_create();
    assert(backend && ble_backend_start(backend));
    assert(!ble_backend_start(backend));
    wait_state(backend, 0);
    uint8_t payload[BLE_MAX_PAYLOAD];
    for(size_t i = 0; i < sizeof(payload); ++i) payload[i] = (uint8_t)i;
    assert(!ble_backend_send(backend, payload, sizeof(payload)));
    notify_method("StartNotify");
    wait_state(backend, 2);
    assert(ble_backend_send(backend, payload, sizeof(payload)));
    assert(!ble_backend_send(backend, payload, 1));
    ble_status_t state = wait_state(backend, 3);
    assert(notification_count == 26 && state.tx_bytes == BLE_MAX_PAYLOAD);
    assert(memcmp(notifications, payload, sizeof(payload)) == 0);
    ble_event_t event;
    while(ble_backend_poll(backend, &event)) { }
    for(int i = 0; i < 70; ++i) {
        DBusMessage * request = dbus_message_new_method_call(app_owner, BLE_RX_PATH, BLE_GATT_CHAR, "WriteValue");
        DBusMessageIter root, array;
        const uint8_t * pointer = payload;
        dbus_message_iter_init_append(request, &root);
        dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "y", &array);
        dbus_message_iter_append_fixed_array(&array, DBUS_TYPE_BYTE, &pointer, 4);
        dbus_message_iter_close_container(&root, &array);
        dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &array);
        dbus_message_iter_close_container(&root, &array);
        send_message(request);
    }
    state = wait_state(backend, 5);
    assert(state.dropped_events == 6);
    int events = 0;
    while(ble_backend_poll(backend, &event)) {
        assert(!event.tx && event.size == 4 && memcmp(event.data, payload, 4) == 0);
        ++events;
    }
    assert(events == 64);
    notify_method("StopNotify");
    wait_state(backend, 4);
    assert(!ble_backend_send(backend, payload, 1));
    ble_backend_stop(backend);
    wait_state(backend, 1);

    reject_advertising = true;
    assert(ble_backend_start(backend));
    state = wait_state(backend, 1);
    assert(state.error && strstr(state.message, "NotSupported"));
    reject_advertising = false;
    stall_registration = true;
    assert(ble_backend_start(backend));
    uint64_t deadline = now_ms() + 2000;
    while(!registration && now_ms() < deadline) pump();
    assert(registration);
    uint64_t stopped_at = now_ms();
    ble_backend_stop(backend);
    wait_state(backend, 1);
    assert(now_ms() - stopped_at < 1000);
    dbus_message_unref(registration);
    registration = NULL;
    stall_registration = false;

    assert(ble_backend_start(backend));
    wait_state(backend, 0);
    dbus_bus_release_name(bus, "org.bluez", NULL);
    state = wait_state(backend, 1);
    assert(state.error && strstr(state.message, "restarted or stopped"));
    ble_backend_destroy(backend);
    dbus_connection_close(bus);
    dbus_connection_unref(bus);
    puts("BLE backend registration, transfer, overflow and cleanup tests passed");
    return 0;
}
