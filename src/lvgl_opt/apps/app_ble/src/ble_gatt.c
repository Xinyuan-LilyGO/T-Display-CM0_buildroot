#include "ble_gatt.h"

#include <string.h>

static void property(DBusMessageIter * dict, const char * name, int type, const void * value)
{
    DBusMessageIter entry, variant;
    char signature[] = { (char)type, '\0' };
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, signature, &variant);
    dbus_message_iter_append_basic(&variant, type, value);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(dict, &entry);
}

static void strings(DBusMessageIter * dict, const char * name, const char * const * values, size_t count)
{
    DBusMessageIter entry, variant, array;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "as", &variant);
    dbus_message_iter_open_container(&variant, DBUS_TYPE_ARRAY, "s", &array);
    for(size_t i = 0; i < count; ++i) dbus_message_iter_append_basic(&array, DBUS_TYPE_STRING, &values[i]);
    dbus_message_iter_close_container(&variant, &array);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(dict, &entry);
}

static void bytes(DBusMessageIter * iter, const uint8_t * data, size_t size)
{
    DBusMessageIter array;
    dbus_message_iter_open_container(iter, DBUS_TYPE_ARRAY, "y", &array);
    if(size) dbus_message_iter_append_fixed_array(&array, DBUS_TYPE_BYTE, &data, (int)size);
    dbus_message_iter_close_container(iter, &array);
}

static void value_property(DBusMessageIter * dict, const ble_gatt_t * gatt)
{
    DBusMessageIter entry, variant;
    const char * name = "Value";
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "ay", &variant);
    bytes(&variant, gatt->value, gatt->value_size);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(dict, &entry);
}

static const char * interface_for(const char * path)
{
    if(!path) return NULL;
    if(strcmp(path, BLE_SERVICE_PATH) == 0) return BLE_GATT_SERVICE;
    if(strcmp(path, BLE_RX_PATH) == 0 || strcmp(path, BLE_TX_PATH) == 0) return BLE_GATT_CHAR;
    if(strcmp(path, BLE_ADV_PATH) == 0) return BLE_ADV;
    return NULL;
}

/* A NULL name returns every property. */
static bool properties(DBusMessageIter * dict, const char * path, const char * name, const ble_gatt_t * gatt)
{
    bool found = false;
#define PROP(n, t, v) do { if(!name || strcmp(name, n) == 0) { \
    property(dict, n, t, &(v)); found = true; } } while(0)
#define STRINGS(n, v) do { if(!name || strcmp(name, n) == 0) { \
    strings(dict, n, v, sizeof(v) / sizeof((v)[0])); found = true; } } while(0)
    if(strcmp(path, BLE_SERVICE_PATH) == 0) {
        const char * uuid = BLE_SERVICE_UUID;
        dbus_bool_t primary = TRUE;
        PROP("UUID", DBUS_TYPE_STRING, uuid);
        PROP("Primary", DBUS_TYPE_BOOLEAN, primary);
    }
    else if(strcmp(path, BLE_RX_PATH) == 0 || strcmp(path, BLE_TX_PATH) == 0) {
        bool tx = strcmp(path, BLE_TX_PATH) == 0;
        const char * uuid = tx ? BLE_TX_UUID : BLE_RX_UUID;
        const char * service = BLE_SERVICE_PATH;
        const char * const tx_flags[] = { "read", "notify" };
        const char * const rx_flags[] = { "write", "write-without-response" };
        PROP("UUID", DBUS_TYPE_STRING, uuid);
        PROP("Service", DBUS_TYPE_OBJECT_PATH, service);
        if(tx) {
            dbus_bool_t notifying = gatt->notifying;
            STRINGS("Flags", tx_flags);
            PROP("Notifying", DBUS_TYPE_BOOLEAN, notifying);
            if(!name || strcmp(name, "Value") == 0) { value_property(dict, gatt); found = true; }
        }
        else STRINGS("Flags", rx_flags);
    }
    else if(strcmp(path, BLE_ADV_PATH) == 0) {
        const char * type = "peripheral";
        const char * local_name = BLE_DEVICE_NAME;
        const char * const uuids[] = { BLE_SERVICE_UUID };
        dbus_bool_t discoverable = TRUE;
        PROP("Type", DBUS_TYPE_STRING, type);
        PROP("LocalName", DBUS_TYPE_STRING, local_name);
        PROP("Discoverable", DBUS_TYPE_BOOLEAN, discoverable);
        STRINGS("ServiceUUIDs", uuids);
    }
#undef PROP
#undef STRINGS
    return found;
}

static DBusMessage * managed_objects(DBusMessage * call, const ble_gatt_t * gatt)
{
    DBusMessage * reply = dbus_message_new_method_return(call);
    if(!reply) return NULL;
    DBusMessageIter root, objects;
    dbus_message_iter_init_append(reply, &root);
    dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{oa{sa{sv}}}", &objects);
    const char * paths[] = { BLE_SERVICE_PATH, BLE_RX_PATH, BLE_TX_PATH };
    for(size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        DBusMessageIter entry, interfaces, iface, dict;
        const char * interface = interface_for(paths[i]);
        dbus_message_iter_open_container(&objects, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_OBJECT_PATH, &paths[i]);
        dbus_message_iter_open_container(&entry, DBUS_TYPE_ARRAY, "{sa{sv}}", &interfaces);
        dbus_message_iter_open_container(&interfaces, DBUS_TYPE_DICT_ENTRY, NULL, &iface);
        dbus_message_iter_append_basic(&iface, DBUS_TYPE_STRING, &interface);
        dbus_message_iter_open_container(&iface, DBUS_TYPE_ARRAY, "{sv}", &dict);
        properties(&dict, paths[i], NULL, gatt);
        dbus_message_iter_close_container(&iface, &dict);
        dbus_message_iter_close_container(&interfaces, &iface);
        dbus_message_iter_close_container(&entry, &interfaces);
        dbus_message_iter_close_container(&objects, &entry);
    }
    dbus_message_iter_close_container(&root, &objects);
    return reply;
}

static DBusMessage * get_properties(DBusMessage * call, const ble_gatt_t * gatt, bool all)
{
    const char * interface;
    const char * name = NULL;
    bool valid = all ? dbus_message_get_args(call, NULL, DBUS_TYPE_STRING, &interface, DBUS_TYPE_INVALID) :
        dbus_message_get_args(call, NULL, DBUS_TYPE_STRING, &interface, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID);
    const char * path = dbus_message_get_path(call);
    const char * expected = interface_for(path);
    if(!valid) return dbus_message_new_error(call, DBUS_ERROR_INVALID_ARGS, "Invalid property arguments");
    if(!expected || strcmp(interface, expected) != 0)
        return dbus_message_new_error(call, DBUS_ERROR_UNKNOWN_INTERFACE, "Unknown interface");

    /* Build the same dictionary for Get and GetAll, preserving identical types. */
    DBusMessage * reply = dbus_message_new_method_return(call);
    if(!reply) return NULL;
    DBusMessageIter root, dict;
    dbus_message_iter_init_append(reply, &root);
    dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &dict);
    bool found = properties(&dict, path, name, gatt);
    dbus_message_iter_close_container(&root, &dict);
    if(!found) {
        dbus_message_unref(reply);
        return dbus_message_new_error(call, DBUS_ERROR_UNKNOWN_PROPERTY, "Unknown property");
    }
    if(all) return reply;

    /* libdbus has no iterator copy operation: extract the variant through a
     * second, small property-specific builder rather than hand-copying values. */
    dbus_message_unref(reply);
    reply = dbus_message_new_method_return(call);
    if(!reply) return NULL;
    dbus_message_iter_init_append(reply, &root);
    DBusMessageIter variant, array;
    const char * text = NULL;
    int type = DBUS_TYPE_STRING;
    if(strcmp(name, "UUID") == 0) text = strcmp(path, BLE_SERVICE_PATH) == 0 ? BLE_SERVICE_UUID :
        strcmp(path, BLE_RX_PATH) == 0 ? BLE_RX_UUID : BLE_TX_UUID;
    else if(strcmp(name, "Service") == 0) { text = BLE_SERVICE_PATH; type = DBUS_TYPE_OBJECT_PATH; }
    else if(strcmp(name, "Type") == 0) text = "peripheral";
    else if(strcmp(name, "LocalName") == 0) text = BLE_DEVICE_NAME;
    if(text) {
        char sig[] = { (char)type, '\0' };
        dbus_message_iter_open_container(&root, DBUS_TYPE_VARIANT, sig, &variant);
        dbus_message_iter_append_basic(&variant, type, &text);
    }
    else if(strcmp(name, "Value") == 0) {
        dbus_message_iter_open_container(&root, DBUS_TYPE_VARIANT, "ay", &variant);
        bytes(&variant, gatt->value, gatt->value_size);
    }
    else if(strcmp(name, "Flags") == 0 || strcmp(name, "ServiceUUIDs") == 0) {
        const char * a = BLE_SERVICE_UUID;
        const char * b = NULL;
        if(strcmp(name, "Flags") == 0) {
            bool tx = strcmp(path, BLE_TX_PATH) == 0;
            a = tx ? "read" : "write";
            b = tx ? "notify" : "write-without-response";
        }
        dbus_message_iter_open_container(&root, DBUS_TYPE_VARIANT, "as", &variant);
        dbus_message_iter_open_container(&variant, DBUS_TYPE_ARRAY, "s", &array);
        dbus_message_iter_append_basic(&array, DBUS_TYPE_STRING, &a);
        if(b) dbus_message_iter_append_basic(&array, DBUS_TYPE_STRING, &b);
        dbus_message_iter_close_container(&variant, &array);
    }
    else {
        dbus_bool_t value = strcmp(name, "Notifying") == 0 ? gatt->notifying : TRUE;
        dbus_message_iter_open_container(&root, DBUS_TYPE_VARIANT, "b", &variant);
        dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &value);
    }
    dbus_message_iter_close_container(&root, &variant);
    return reply;
}

static bool options(DBusMessageIter * iter, dbus_uint16_t * offset, bool * prepare)
{
    DBusMessageIter dict;
    dbus_message_iter_recurse(iter, &dict);
    while(dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry, value;
        const char * key;
        dbus_message_iter_recurse(&dict, &entry);
        dbus_message_iter_get_basic(&entry, &key);
        dbus_message_iter_next(&entry);
        dbus_message_iter_recurse(&entry, &value);
        if(strcmp(key, "offset") == 0) {
            if(dbus_message_iter_get_arg_type(&value) != DBUS_TYPE_UINT16) return false;
            dbus_message_iter_get_basic(&value, offset);
        }
        else if(strcmp(key, "prepare-authorize") == 0) {
            dbus_bool_t flag;
            if(dbus_message_iter_get_arg_type(&value) != DBUS_TYPE_BOOLEAN) return false;
            dbus_message_iter_get_basic(&value, &flag);
            *prepare = flag;
        }
        dbus_message_iter_next(&dict);
    }
    return true;
}

DBusMessage * ble_gatt_reply(ble_gatt_t * gatt, DBusMessage * call)
{
    const char * path = dbus_message_get_path(call);
    if(!path || dbus_message_get_type(call) != DBUS_MESSAGE_TYPE_METHOD_CALL) return NULL;
    bool app = strcmp(path, BLE_APP_PATH) == 0;
    const char * interface = interface_for(path);
    if(!app && !interface) return NULL;
    if(dbus_message_is_method_call(call, BLE_OBJECT_MANAGER, "GetManagedObjects") && app) {
        if(!dbus_message_has_signature(call, "")) goto invalid;
        return managed_objects(call, gatt);
    }
    if(dbus_message_is_method_call(call, DBUS_INTERFACE_PROPERTIES, "GetAll")) return get_properties(call, gatt, true);
    if(dbus_message_is_method_call(call, DBUS_INTERFACE_PROPERTIES, "Get")) return get_properties(call, gatt, false);
    if(dbus_message_is_method_call(call, DBUS_INTERFACE_PROPERTIES, "Set"))
        return dbus_message_new_error(call, DBUS_ERROR_PROPERTY_READ_ONLY, "Properties are read-only");
    if(dbus_message_is_method_call(call, BLE_ADV, "Release") && strcmp(path, BLE_ADV_PATH) == 0) {
        if(!dbus_message_has_signature(call, "")) goto invalid;
        if(gatt->released) gatt->released(gatt->user);
        return dbus_message_new_method_return(call);
    }
    if(!interface || strcmp(interface, BLE_GATT_CHAR) != 0)
        return dbus_message_new_error(call, DBUS_ERROR_UNKNOWN_METHOD, "Unknown method");
    if(!gatt->enabled) return dbus_message_new_error(call, "org.bluez.Error.NotReady", "Start BLE first");
    bool tx = strcmp(path, BLE_TX_PATH) == 0;
    if(dbus_message_is_method_call(call, BLE_GATT_CHAR, "WriteValue")) {
        if(tx) goto denied;
        if(!dbus_message_has_signature(call, "aya{sv}")) goto invalid;
        DBusMessageIter root, array;
        const uint8_t * data = NULL;
        int size = 0;
        dbus_uint16_t offset = 0;
        bool prepare = false;
        dbus_message_iter_init(call, &root);
        dbus_message_iter_recurse(&root, &array);
        dbus_message_iter_get_fixed_array(&array, &data, &size);
        dbus_message_iter_next(&root);
        if(!options(&root, &offset, &prepare)) goto invalid;
        if(offset) return dbus_message_new_error(call, "org.bluez.Error.InvalidOffset", "Only offset zero is supported");
        if(prepare) return dbus_message_new_error(call, "org.bluez.Error.NotSupported", "Prepared writes are not supported");
        if(size > BLE_MAX_PAYLOAD) return dbus_message_new_error(call, "org.bluez.Error.InvalidValueLength", "Maximum write is 512 bytes");
        if(gatt->received) gatt->received(gatt->user, data, (size_t)size);
        return dbus_message_new_method_return(call);
    }
    if(dbus_message_is_method_call(call, BLE_GATT_CHAR, "ReadValue")) {
        if(!tx) goto denied;
        if(!dbus_message_has_signature(call, "a{sv}")) goto invalid;
        DBusMessageIter root;
        dbus_uint16_t offset = 0;
        bool prepare = false;
        dbus_message_iter_init(call, &root);
        if(!options(&root, &offset, &prepare)) goto invalid;
        if(offset > gatt->value_size)
            return dbus_message_new_error(call, "org.bluez.Error.InvalidOffset", "Offset exceeds value length");
        DBusMessage * reply = dbus_message_new_method_return(call);
        if(!reply) return NULL;
        dbus_message_iter_init_append(reply, &root);
        bytes(&root, gatt->value + offset, gatt->value_size - offset);
        return reply;
    }
    bool start = dbus_message_is_method_call(call, BLE_GATT_CHAR, "StartNotify");
    bool stop = dbus_message_is_method_call(call, BLE_GATT_CHAR, "StopNotify");
    if(start || stop) {
        if(!tx) goto denied;
        if(!dbus_message_has_signature(call, "")) goto invalid;
        if(start && gatt->notifying)
            return dbus_message_new_error(call, "org.bluez.Error.InProgress", "Notifications already active");
        gatt->notifying = start;
        if(gatt->subscription) gatt->subscription(gatt->user, start);
        return dbus_message_new_method_return(call);
    }
    return dbus_message_new_error(call, DBUS_ERROR_UNKNOWN_METHOD, "Unknown method");
invalid:
    return dbus_message_new_error(call, DBUS_ERROR_INVALID_ARGS, "Invalid method arguments");
denied:
    return dbus_message_new_error(call, "org.bluez.Error.NotPermitted", "Operation not supported on this characteristic");
}

static DBusMessage * changed_signal(const ble_gatt_t * gatt, bool value)
{
    DBusMessage * message = dbus_message_new_signal(BLE_TX_PATH, DBUS_INTERFACE_PROPERTIES, "PropertiesChanged");
    if(!message) return NULL;
    DBusMessageIter root, dict, invalidated;
    const char * interface = BLE_GATT_CHAR;
    dbus_message_iter_init_append(message, &root);
    dbus_message_iter_append_basic(&root, DBUS_TYPE_STRING, &interface);
    dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &dict);
    if(value) value_property(&dict, gatt);
    else {
        dbus_bool_t notifying = gatt->notifying;
        property(&dict, "Notifying", DBUS_TYPE_BOOLEAN, &notifying);
    }
    dbus_message_iter_close_container(&root, &dict);
    dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "s", &invalidated);
    dbus_message_iter_close_container(&root, &invalidated);
    return message;
}

DBusMessage * ble_gatt_value_signal(ble_gatt_t * gatt, const uint8_t * data, size_t size)
{
    if(!gatt->enabled || !gatt->notifying || size > sizeof(gatt->value) || !size) return NULL;
    memcpy(gatt->value, data, size);
    gatt->value_size = size;
    return changed_signal(gatt, true);
}

DBusMessage * ble_gatt_notifying_signal(const ble_gatt_t * gatt)
{
    return changed_signal(gatt, false);
}
