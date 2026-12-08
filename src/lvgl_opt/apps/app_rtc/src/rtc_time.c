#include "rtc_time.h"
#include <stddef.h>

int rtc_days_in_month(int year, int month)
{
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if(year < 1970 || year > 9999 || month < 1 || month > 12) return 0;
    return days[month - 1] +
           (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
}

bool rtc_datetime_valid(const rtc_datetime_t * value)
{
    if(value == NULL) return false;
    return value->day >= 1 && value->day <= rtc_days_in_month(value->year, value->month) &&
           value->hour >= 0 && value->hour <= 23 &&
           value->minute >= 0 && value->minute <= 59 &&
           value->second >= 0 && value->second <= 59;
}

static int64_t days_before_year(int year)
{
    int64_t y = year - 1;
    return 365 * y + y / 4 - y / 100 + y / 400;
}

bool rtc_datetime_to_epoch(const rtc_datetime_t * value, int64_t * seconds)
{
    if(seconds == NULL || !rtc_datetime_valid(value)) return false;
    int64_t days = days_before_year(value->year) - days_before_year(1970);
    for(int month = 1; month < value->month; ++month)
        days += rtc_days_in_month(value->year, month);
    days += value->day - 1;
    *seconds = days * 86400 + value->hour * 3600 + value->minute * 60 + value->second;
    return true;
}

int rtc_datetime_weekday(const rtc_datetime_t * value)
{
    int64_t seconds;
    if(!rtc_datetime_to_epoch(value, &seconds)) return -1;
    return (int)((seconds / 86400 + 4) % 7);
}
