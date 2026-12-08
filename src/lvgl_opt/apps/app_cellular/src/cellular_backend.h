#ifndef CELLULAR_BACKEND_H
#define CELLULAR_BACKEND_H

#include <stdbool.h>
#include <pthread.h>

#define CELLULAR_DEVICE_LENGTH 128
#define CELLULAR_VALUE_LENGTH  96

typedef enum {
    CELLULAR_STATE_IDLE,
    CELLULAR_STATE_READING,
    CELLULAR_STATE_READY,
    CELLULAR_STATE_NO_MODEM,
    CELLULAR_STATE_NO_SIM,
    CELLULAR_STATE_SIM_LOCKED,
    CELLULAR_STATE_ERROR
} cellular_state_t;

typedef struct {
    cellular_state_t state;
    bool modem_present;
    bool sim_present;
    int signal_percent;
    int signal_dbm;
    char device[CELLULAR_DEVICE_LENGTH];
    char iccid[CELLULAR_VALUE_LENGTH];
    char imsi[CELLULAR_VALUE_LENGTH];
    char imei[CELLULAR_VALUE_LENGTH];
    char firmware[CELLULAR_VALUE_LENGTH];
    char operator_name[CELLULAR_VALUE_LENGTH];
    char registration[CELLULAR_VALUE_LENGTH];
    char message[CELLULAR_VALUE_LENGTH];
} cellular_info_t;

typedef struct {
    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t condition;
    bool running;
    bool request_pending;
    bool result_pending;
    cellular_info_t result;
} cellular_backend_t;

int cellular_backend_init(cellular_backend_t * backend);
void cellular_backend_deinit(cellular_backend_t * backend);
bool cellular_backend_request(cellular_backend_t * backend);
bool cellular_backend_poll(cellular_backend_t * backend, cellular_info_t * info);

#endif /* CELLULAR_BACKEND_H */
