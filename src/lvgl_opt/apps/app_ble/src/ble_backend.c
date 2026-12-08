#define _POSIX_C_SOURCE 200809L
#include "ble_backend.h"
#include "ble_gatt.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define EVENT_CAPACITY 64
#define CALL_TIMEOUT_MS 6000
#define BLUEZ "org.bluez"
#define ADAPTER "org.bluez.Adapter1"
#define GATT_MANAGER "org.bluez.GattManager1"
#define ADV_MANAGER "org.bluez.LEAdvertisingManager1"

typedef enum { IDLE, DISCOVER, POWER, REGISTER_APP, REGISTER_ADV, ACTIVE } phase_t;

struct ble_backend {
    pthread_t thread;
    pthread_mutex_t mutex;
    bool quit, start_requested, stop_requested;
    ble_status_t status;
    ble_event_t events[EVENT_CAPACITY];
    size_t event_head, event_count;
    uint8_t send_data[BLE_MAX_PAYLOAD];
    size_t send_size, send_offset;
    /* Everything below is owned exclusively by the worker. */
    DBusConnection * bus;
    ble_gatt_t gatt;
    phase_t phase;
    dbus_uint32_t pending_serial;
    uint64_t deadline;
    char adapter_path[256];
    char bluez_owner[128];
};

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static void message(ble_backend_t * backend, const char * text, bool error)
{
    pthread_mutex_lock(&backend->mutex);
    snprintf(backend->status.message, sizeof(backend->status.message), "%s", text);
    backend->status.error = error;
    pthread_mutex_unlock(&backend->mutex);
}

static void record(ble_backend_t * backend, bool tx, const uint8_t * data, size_t size)
{
    pthread_mutex_lock(&backend->mutex);
    if(backend->event_count == EVENT_CAPACITY) {
        backend->event_head = (backend->event_head + 1) % EVENT_CAPACITY;
        --backend->event_count;
        ++backend->status.dropped_events;
    }
    ble_event_t * event = &backend->events[(backend->event_head + backend->event_count++) % EVENT_CAPACITY];
    event->tx = tx;
    event->size = size;
    if(size) memcpy(event->data, data, size);
    if(tx) backend->status.tx_bytes += size;
    else backend->status.rx_bytes += size;
    pthread_mutex_unlock(&backend->mutex);
}

static void received(void * user, const uint8_t * data, size_t size)
{
    record(user, false, data, size);
}

static void subscription(void * user, bool enabled)
{
    ble_backend_t * backend = user;
    pthread_mutex_lock(&backend->mutex);
    bool interrupted = backend->status.sending && !enabled;
    backend->status.subscribed = enabled;
    if(!enabled) {
        backend->send_size = backend->send_offset = 0;
        backend->status.sending = false;
    }
    pthread_mutex_unlock(&backend->mutex);
    message(backend, enabled ? "Phone subscribed. Ready to send and receive." :
        interrupted ? "Subscription ended. Remaining send bytes were cancelled." :
        "No notification subscriber. Connect and enable TX notifications on your phone.", interrupted);
}

static void released(void * user)
{
    ble_backend_t * backend = user;
    /* Finish the incoming Release reply before closing our private connection. */
    pthread_mutex_lock(&backend->mutex);
    backend->stop_requested = true;
    pthread_mutex_unlock(&backend->mutex);
    message(backend, "Bluetooth advertising was released. Tap Start to retry.", true);
}

static void close_bus(ble_backend_t * backend)
{
    /* BlueZ removes this client's advertisements, services and subscriptions
     * when its private bus connection disappears. No shared service is stopped. */
    if(backend->bus) {
        dbus_connection_close(backend->bus);
        dbus_connection_unref(backend->bus);
        backend->bus = NULL;
    }
    backend->phase = IDLE;
    backend->pending_serial = 0;
    backend->gatt.enabled = backend->gatt.notifying = false;
    backend->gatt.value_size = 0;
    backend->bluez_owner[0] = '\0';
    pthread_mutex_lock(&backend->mutex);
    backend->status.busy = backend->status.active = backend->status.subscribed = backend->status.sending = false;
    backend->send_size = backend->send_offset = 0;
    pthread_mutex_unlock(&backend->mutex);
}

static void fail(ble_backend_t * backend, const char * text)
{
    close_bus(backend);
    message(backend, text, true);
}

static bool send_call(ble_backend_t * backend, DBusMessage * call, phase_t phase)
{
    if(!call) { fail(backend, "Unable to allocate Bluetooth request."); return false; }
    bool sent = dbus_connection_send(backend->bus, call, &backend->pending_serial);
    dbus_message_unref(call);
    if(!sent) { fail(backend, "Unable to send Bluetooth request."); return false; }
    backend->phase = phase;
    backend->deadline = now_ms() + CALL_TIMEOUT_MS;
    return true;
}

static void register_object(ble_backend_t * backend, bool advertisement)
{
    DBusMessage * call = dbus_message_new_method_call(BLUEZ, backend->adapter_path,
        advertisement ? ADV_MANAGER : GATT_MANAGER,
        advertisement ? "RegisterAdvertisement" : "RegisterApplication");
    if(call) {
        const char * path = advertisement ? BLE_ADV_PATH : BLE_APP_PATH;
        DBusMessageIter root, options;
        dbus_message_iter_init_append(call, &root);
        dbus_message_iter_append_basic(&root, DBUS_TYPE_OBJECT_PATH, &path);
        dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &options);
        dbus_message_iter_close_container(&root, &options);
    }
    send_call(backend, call, advertisement ? REGISTER_ADV : REGISTER_APP);
}

static bool find_adapter(ble_backend_t * backend, DBusMessage * reply)
{
    if(!dbus_message_has_signature(reply, "a{oa{sa{sv}}}")) return false;
    const char * selected = getenv("BLUETOOTH_INTERFACE");
    DBusMessageIter root, objects;
    dbus_message_iter_init(reply, &root);
    dbus_message_iter_recurse(&root, &objects);
    while(dbus_message_iter_get_arg_type(&objects) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry, interfaces;
        const char * path;
        bool adapter = false, gatt = false, advertising = false;
        dbus_message_iter_recurse(&objects, &entry);
        dbus_message_iter_get_basic(&entry, &path);
        dbus_message_iter_next(&entry);
        dbus_message_iter_recurse(&entry, &interfaces);
        while(dbus_message_iter_get_arg_type(&interfaces) == DBUS_TYPE_DICT_ENTRY) {
            DBusMessageIter iface;
            const char * name;
            dbus_message_iter_recurse(&interfaces, &iface);
            dbus_message_iter_get_basic(&iface, &name);
            adapter |= strcmp(name, ADAPTER) == 0;
            gatt |= strcmp(name, GATT_MANAGER) == 0;
            advertising |= strcmp(name, ADV_MANAGER) == 0;
            dbus_message_iter_next(&interfaces);
        }
        const char * short_name = strrchr(path, '/');
        if(adapter && gatt && advertising && short_name &&
           (!selected || !*selected || strcmp(selected, short_name + 1) == 0)) {
            snprintf(backend->adapter_path, sizeof(backend->adapter_path), "%s", path);
            pthread_mutex_lock(&backend->mutex);
            snprintf(backend->status.adapter, sizeof(backend->status.adapter), "%s", short_name + 1);
            pthread_mutex_unlock(&backend->mutex);
            return true;
        }
        dbus_message_iter_next(&objects);
    }
    return false;
}

static void power_adapter(ble_backend_t * backend)
{
    DBusMessage * call = dbus_message_new_method_call(BLUEZ, backend->adapter_path, DBUS_INTERFACE_PROPERTIES, "Set");
    if(call) {
        DBusMessageIter root, variant;
        const char * interface = ADAPTER;
        const char * property = "Powered";
        dbus_bool_t powered = TRUE;
        dbus_message_iter_init_append(call, &root);
        dbus_message_iter_append_basic(&root, DBUS_TYPE_STRING, &interface);
        dbus_message_iter_append_basic(&root, DBUS_TYPE_STRING, &property);
        dbus_message_iter_open_container(&root, DBUS_TYPE_VARIANT, "b", &variant);
        dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &powered);
        dbus_message_iter_close_container(&root, &variant);
    }
    send_call(backend, call, POWER);
}

static void handle_reply(ble_backend_t * backend, DBusMessage * reply)
{
    if(dbus_message_get_type(reply) == DBUS_MESSAGE_TYPE_ERROR) {
        const char * reason = dbus_message_get_error_name(reply);
        const char * detail = "";
        DBusMessageIter root;
        if(dbus_message_iter_init(reply, &root) && dbus_message_iter_get_arg_type(&root) == DBUS_TYPE_STRING)
            dbus_message_iter_get_basic(&root, &detail);
        char text[256];
        snprintf(text, sizeof(text), "BLE start failed: %s. %.130s", reason ? reason : "D-Bus error", detail);
        fail(backend, text);
        return;
    }
    backend->pending_serial = 0;
    switch(backend->phase) {
        case DISCOVER:
            if(!find_adapter(backend, reply)) {
                fail(backend, "No BLE peripheral adapter found. Check BlueZ, adapter support and BLUETOOTH_INTERFACE.");
                break;
            }
            snprintf(backend->bluez_owner, sizeof(backend->bluez_owner), "%s", dbus_message_get_sender(reply));
            power_adapter(backend);
            break;
        case POWER:
            backend->gatt.enabled = true;
            register_object(backend, false);
            break;
        case REGISTER_APP: register_object(backend, true); break;
        case REGISTER_ADV:
            backend->phase = ACTIVE;
            pthread_mutex_lock(&backend->mutex);
            backend->status.busy = false;
            backend->status.active = true;
            pthread_mutex_unlock(&backend->mutex);
            message(backend, backend->gatt.notifying ? "Phone subscribed. Ready to send and receive." :
                    "Advertising as " BLE_DEVICE_NAME ". Connect using a BLE app on your phone.", false);
            break;
        default: break;
    }
}

static void start_bus(ble_backend_t * backend)
{
    DBusError error;
    dbus_error_init(&error);
    backend->bus = dbus_bus_get_private(DBUS_BUS_SYSTEM, &error);
    if(!backend->bus) {
        char text[256];
        snprintf(text, sizeof(text), "System D-Bus unavailable: %.210s", error.message ? error.message : "connection failed");
        dbus_error_free(&error);
        fail(backend, text);
        return;
    }
    dbus_connection_set_exit_on_disconnect(backend->bus, FALSE);
    dbus_bus_add_match(backend->bus,
        "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.bluez'", NULL);
    dbus_bus_add_match(backend->bus,
        "type='signal',sender='org.bluez',interface='org.freedesktop.DBus.Properties',arg0='org.bluez.Adapter1'", NULL);
    dbus_bus_add_match(backend->bus,
        "type='signal',sender='org.bluez',interface='org.freedesktop.DBus.ObjectManager',member='InterfacesRemoved'", NULL);
    /* BlueZ identifies registrations by this private connection's unique name
     * and object path. Owning a well-known name is unnecessary and can be
     * denied by the system bus even when BlueZ access is permitted. */
    send_call(backend, dbus_message_new_method_call(BLUEZ, "/", BLE_OBJECT_MANAGER,
                                                   "GetManagedObjects"), DISCOVER);
}

static void handle_signal(ble_backend_t * backend, DBusMessage * incoming)
{
    if(dbus_message_is_signal(incoming, DBUS_INTERFACE_DBUS, "NameOwnerChanged") &&
       dbus_message_has_sender(incoming, DBUS_SERVICE_DBUS)) {
        const char * name, * old_owner, * new_owner;
        if(dbus_message_get_args(incoming, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old_owner,
            DBUS_TYPE_STRING, &new_owner, DBUS_TYPE_INVALID) && strcmp(name, BLUEZ) == 0 && *old_owner)
            fail(backend, "Bluetooth service restarted or stopped. Tap Start to reconnect.");
        return;
    }
    if(!dbus_message_has_sender(incoming, backend->bluez_owner)) return;
    if(dbus_message_is_signal(incoming, BLE_OBJECT_MANAGER, "InterfacesRemoved") &&
       dbus_message_has_signature(incoming, "oas")) {
        DBusMessageIter root;
        const char * path;
        dbus_message_iter_init(incoming, &root);
        dbus_message_iter_get_basic(&root, &path);
        if(strcmp(path, backend->adapter_path) == 0) fail(backend, "Bluetooth adapter removed. Reconnect it and tap Start.");
    }
    else if(dbus_message_is_signal(incoming, DBUS_INTERFACE_PROPERTIES, "PropertiesChanged") &&
            dbus_message_has_path(incoming, backend->adapter_path) && dbus_message_has_signature(incoming, "sa{sv}as")) {
        DBusMessageIter root, dict;
        const char * interface;
        dbus_message_iter_init(incoming, &root);
        dbus_message_iter_get_basic(&root, &interface);
        if(strcmp(interface, ADAPTER) != 0) return;
        dbus_message_iter_next(&root);
        dbus_message_iter_recurse(&root, &dict);
        while(dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
            DBusMessageIter entry, value;
            const char * key;
            dbus_message_iter_recurse(&dict, &entry);
            dbus_message_iter_get_basic(&entry, &key);
            dbus_message_iter_next(&entry);
            dbus_message_iter_recurse(&entry, &value);
            if(strcmp(key, "Powered") == 0 && dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_BOOLEAN) {
                dbus_bool_t powered;
                dbus_message_iter_get_basic(&value, &powered);
                if(!powered && backend->phase >= REGISTER_APP) {
                    fail(backend, "Bluetooth was powered off. Tap Start to enable it again.");
                    return;
                }
            }
            dbus_message_iter_next(&dict);
        }
    }
}

static void handle_message(ble_backend_t * backend, DBusMessage * incoming)
{
    int type = dbus_message_get_type(incoming);
    if((type == DBUS_MESSAGE_TYPE_METHOD_RETURN || type == DBUS_MESSAGE_TYPE_ERROR) &&
       backend->pending_serial && dbus_message_get_reply_serial(incoming) == backend->pending_serial) {
        handle_reply(backend, incoming);
    }
    else if(type == DBUS_MESSAGE_TYPE_SIGNAL) handle_signal(backend, incoming);
    else if(type == DBUS_MESSAGE_TYPE_METHOD_CALL) {
        /* Only the BlueZ owner discovered on this connection may invoke GATT. */
        bool was_notifying = backend->gatt.notifying;
        DBusMessage * reply = *backend->bluez_owner && dbus_message_has_sender(incoming, backend->bluez_owner) ?
            ble_gatt_reply(&backend->gatt, incoming) :
            dbus_message_new_error(incoming, DBUS_ERROR_ACCESS_DENIED, "Only BlueZ may invoke this service");
        if(!reply) reply = dbus_message_new_error(incoming, DBUS_ERROR_UNKNOWN_METHOD, "Unknown object or method");
        if(reply) {
            dbus_connection_send(backend->bus, reply, NULL);
            dbus_message_unref(reply);
        }
        if(was_notifying != backend->gatt.notifying) {
            DBusMessage * signal = ble_gatt_notifying_signal(&backend->gatt);
            if(signal) { dbus_connection_send(backend->bus, signal, NULL); dbus_message_unref(signal); }
        }
    }
}

static void send_chunk(ble_backend_t * backend)
{
    uint8_t data[BLE_NOTIFY_CHUNK];
    size_t size = 0;
    pthread_mutex_lock(&backend->mutex);
    if(!backend->stop_requested && backend->status.active && backend->gatt.notifying &&
       backend->send_offset < backend->send_size) {
        size = backend->send_size - backend->send_offset;
        if(size > sizeof(data)) size = sizeof(data);
        memcpy(data, backend->send_data + backend->send_offset, size);
    }
    pthread_mutex_unlock(&backend->mutex);
    if(!size) return;
    DBusMessage * signal = ble_gatt_value_signal(&backend->gatt, data, size);
    bool sent = signal && dbus_connection_send(backend->bus, signal, NULL);
    if(signal) dbus_message_unref(signal);
    if(!sent) { fail(backend, "Notification failed. Remaining send bytes were cancelled."); return; }
    record(backend, true, data, size);
    pthread_mutex_lock(&backend->mutex);
    backend->send_offset += size;
    bool done = backend->send_offset == backend->send_size;
    if(done) backend->status.sending = false;
    pthread_mutex_unlock(&backend->mutex);
    if(done) message(backend, "Notification data submitted. Check receipt on your phone.", false);
}

static void * worker(void * user)
{
    ble_backend_t * backend = user;
    while(true) {
        pthread_mutex_lock(&backend->mutex);
        bool quit = backend->quit;
        bool stop = backend->stop_requested;
        bool start = backend->start_requested;
        backend->stop_requested = backend->start_requested = false;
        pthread_mutex_unlock(&backend->mutex);
        if(quit) break;
        if(stop) close_bus(backend);
        else if(start && !backend->bus) start_bus(backend);
        if(backend->bus) {
            if(!dbus_connection_read_write(backend->bus, 0)) fail(backend, "System D-Bus disconnected. Tap Start to retry.");
            /* Bound work per tick so a continuous RX stream cannot starve Stop/TX. */
            for(int i = 0; backend->bus && i < 32; ++i) {
                DBusMessage * incoming = dbus_connection_pop_message(backend->bus);
                if(!incoming) break;
                handle_message(backend, incoming);
                dbus_message_unref(incoming);
            }
            if(backend->bus && backend->pending_serial && now_ms() >= backend->deadline)
                fail(backend, "Bluetooth request timed out. Check bluetoothd and adapter permissions, then retry.");
            if(backend->bus) send_chunk(backend);
        }
        struct timespec delay = { 0, 20000000 };
        nanosleep(&delay, NULL);
    }
    close_bus(backend);
    return NULL;
}

ble_backend_t * ble_backend_create(void)
{
    if(!dbus_threads_init_default()) return NULL;
    ble_backend_t * backend = calloc(1, sizeof(*backend));
    if(!backend) return NULL;
    if(pthread_mutex_init(&backend->mutex, NULL) != 0) { free(backend); return NULL; }
    backend->gatt.user = backend;
    backend->gatt.received = received;
    backend->gatt.subscription = subscription;
    backend->gatt.released = released;
    snprintf(backend->status.message, sizeof(backend->status.message), "Tap Start to make this device discoverable to your phone.");
    if(pthread_create(&backend->thread, NULL, worker, backend) != 0) {
        pthread_mutex_destroy(&backend->mutex);
        free(backend);
        return NULL;
    }
    return backend;
}

void ble_backend_destroy(ble_backend_t * backend)
{
    if(!backend) return;
    pthread_mutex_lock(&backend->mutex);
    backend->quit = true;
    pthread_mutex_unlock(&backend->mutex);
    pthread_join(backend->thread, NULL);
    pthread_mutex_destroy(&backend->mutex);
    free(backend);
}

bool ble_backend_start(ble_backend_t * backend)
{
    if(!backend) return false;
    pthread_mutex_lock(&backend->mutex);
    bool allowed = !backend->status.busy && !backend->status.active && !backend->stop_requested;
    if(allowed) {
        backend->start_requested = true;
        backend->status.busy = true;
        backend->status.error = false;
        snprintf(backend->status.message, sizeof(backend->status.message), "Starting BLE service and advertising...");
    }
    pthread_mutex_unlock(&backend->mutex);
    return allowed;
}

void ble_backend_stop(ble_backend_t * backend)
{
    if(!backend) return;
    pthread_mutex_lock(&backend->mutex);
    backend->stop_requested = true;
    backend->start_requested = false;
    backend->status.busy = true;
    backend->status.error = false;
    snprintf(backend->status.message, sizeof(backend->status.message), "BLE stopped. Tap Start to advertise again.");
    pthread_mutex_unlock(&backend->mutex);
}

bool ble_backend_send(ble_backend_t * backend, const uint8_t * data, size_t size)
{
    if(!backend || !data || !size || size > BLE_MAX_PAYLOAD) return false;
    pthread_mutex_lock(&backend->mutex);
    bool allowed = backend->status.active && backend->status.subscribed && !backend->status.sending && !backend->status.busy;
    if(allowed) {
        memcpy(backend->send_data, data, size);
        backend->send_size = size;
        backend->send_offset = 0;
        backend->status.sending = true;
        backend->status.error = false;
        snprintf(backend->status.message, sizeof(backend->status.message), "Sending notifications...");
    }
    pthread_mutex_unlock(&backend->mutex);
    return allowed;
}

void ble_backend_snapshot(ble_backend_t * backend, ble_status_t * status)
{
    if(!backend) {
        memset(status, 0, sizeof(*status));
        status->error = true;
        snprintf(status->message, sizeof(status->message), "Unable to start Bluetooth worker.");
        return;
    }
    pthread_mutex_lock(&backend->mutex);
    *status = backend->status;
    pthread_mutex_unlock(&backend->mutex);
}

bool ble_backend_poll(ble_backend_t * backend, ble_event_t * event)
{
    if(!backend) return false;
    pthread_mutex_lock(&backend->mutex);
    bool available = backend->event_count != 0;
    if(available) {
        *event = backend->events[backend->event_head];
        backend->event_head = (backend->event_head + 1) % EVENT_CAPACITY;
        --backend->event_count;
    }
    pthread_mutex_unlock(&backend->mutex);
    return available;
}
