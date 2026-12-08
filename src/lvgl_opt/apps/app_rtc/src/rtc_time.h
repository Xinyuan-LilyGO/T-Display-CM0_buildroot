#ifndef APP_RTC_TIME_H
#define APP_RTC_TIME_H

#include <stdbool.h>
#include <stdint.h>

/* Calendar values are always UTC, with a full year and a 1-based month. */
typedef struct {
    int year, month, day;
    int hour, minute, second;
} rtc_datetime_t;

int rtc_days_in_month(int year, int month);
bool rtc_datetime_valid(const rtc_datetime_t * value);
bool rtc_datetime_to_epoch(const rtc_datetime_t * value, int64_t * seconds);
int rtc_datetime_weekday(const rtc_datetime_t * value); /* Sunday = 0 */

#endif
