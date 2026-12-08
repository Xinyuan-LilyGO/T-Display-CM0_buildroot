#ifndef LAUNCHER_H
#define LAUNCHER_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Create the phone-style app launcher UI.
 * Call once after LVGL display backend is ready.
 */
void launcher_create(void);

#ifdef __cplusplus
}
#endif

#endif /* LAUNCHER_H */
