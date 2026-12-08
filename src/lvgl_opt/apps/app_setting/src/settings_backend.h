#ifndef SETTINGS_BACKEND_H
#define SETTINGS_BACKEND_H

#include <stdbool.h>
#include <pthread.h>

#define SETTINGS_MAX_WIFI_NETWORKS 20
#define SETTINGS_MAX_BT_DEVICES 8

typedef enum {
    SETTINGS_WIFI_SECURITY_UNKNOWN = 0,
    SETTINGS_WIFI_SECURITY_OPEN,
    SETTINGS_WIFI_SECURITY_WPA_PSK,
    SETTINGS_WIFI_SECURITY_WPA_SAE,
    SETTINGS_WIFI_SECURITY_WPA_PSK_SAE,
    SETTINGS_WIFI_SECURITY_WEP,
    SETTINGS_WIFI_SECURITY_OWE,
    SETTINGS_WIFI_SECURITY_ENTERPRISE
} settings_wifi_security_t;

typedef struct {
    char ssid[96];
    int signal;
    settings_wifi_security_t security;
    bool connected;
} settings_wifi_network_t;

typedef struct {
    char address[18];
    char name[96];
    bool connected;
} settings_bt_device_t;

typedef enum {
    SETTINGS_TASK_NONE = 0,
    SETTINGS_TASK_INITIALIZE,
    SETTINGS_TASK_WIFI_POWER,
    SETTINGS_TASK_WIFI_SCAN,
    SETTINGS_TASK_WIFI_CONNECT,
    SETTINGS_TASK_BT_POWER,
    SETTINGS_TASK_BT_SCAN,
    SETTINGS_TASK_BT_CONNECT,
    SETTINGS_TASK_SHUTDOWN,
    SETTINGS_TASK_SCREEN_ROTATION
} settings_task_t;

typedef struct {
    settings_task_t task;
    bool success;
    bool cancelled;
    bool timed_out;
    bool partial;
    bool wifi_on;
    bool bluetooth_on;
    bool bluetooth_state_known;
    char message[256];
    settings_wifi_network_t wifi[SETTINGS_MAX_WIFI_NETWORKS];
    int wifi_count;
    settings_bt_device_t bluetooth[SETTINGS_MAX_BT_DEVICES];
    int bluetooth_count;
} settings_backend_result_t;

typedef struct {
    pthread_mutex_t lock;
    bool busy;
    bool result_ready;
    bool cancel_requested;
    settings_task_t task;
    bool requested_power;
    settings_wifi_security_t wifi_security;
    char argument[96];
    char secret[128];
    settings_backend_result_t result;
} settings_backend_t;

void settings_backend_init(settings_backend_t * backend);
void settings_backend_deinit(settings_backend_t * backend);
bool settings_backend_submit(settings_backend_t * backend, settings_task_t task,
                             bool requested_power,
                             settings_wifi_security_t wifi_security,
                             const char * argument,
                             const char * secret);
bool settings_backend_poll(settings_backend_t * backend,
                           settings_backend_result_t * result);
bool settings_backend_cancel_scan(settings_backend_t * backend);

#endif /* SETTINGS_BACKEND_H */
