#ifndef APP_RTC_BACKEND_H
#define APP_RTC_BACKEND_H

#include <stddef.h>
#include "rtc_time.h"

#define RTC_ERROR_SIZE 256

typedef struct {
    bool rtc_available;
    bool system_available;
    rtc_datetime_t rtc;
    rtc_datetime_t system_utc;
    int64_t offset_seconds; /* RTC minus system time, at one-second resolution. */
    char system_local[96];
    char error[RTC_ERROR_SIZE];
} rtc_status_t;

/* RTC_DEVICE defaults to /dev/rtc0. No clock is changed by reading. */
const char * rtc_device_path(void);
void rtc_backend_read(rtc_status_t * status);
bool rtc_backend_set(const rtc_datetime_t * value, char * error, size_t size);
bool rtc_backend_system_to_rtc(char * error, size_t size);
bool rtc_backend_rtc_to_system(char * error, size_t size);

#endif
