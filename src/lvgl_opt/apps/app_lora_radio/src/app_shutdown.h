#ifndef LORA_APP_SHUTDOWN_H
#define LORA_APP_SHUTDOWN_H

#ifdef __cplusplus
extern "C" {
#endif

int app_shutdown_install(void);
int app_shutdown_requested(void);
/* Signal-safe, idempotent. Arms a two-second forced-exit deadline once. */
void app_shutdown_begin(void);

#ifdef __cplusplus
}
#endif
#endif
