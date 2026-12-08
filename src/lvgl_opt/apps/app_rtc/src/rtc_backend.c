#define _POSIX_C_SOURCE 200809L

#include "rtc_backend.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/rtc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

const char * rtc_device_path(void)
{
    const char * path = getenv("RTC_DEVICE");
    return path != NULL && path[0] != '\0' ? path : "/dev/rtc0";
}

static bool fail(char * error, size_t size, const char * action, int code)
{
    if(error != NULL && size > 0) {
        if(code == EACCES || code == EPERM)
            snprintf(error, size, "%s: permission denied. Check device access / CAP_SYS_TIME.", action);
        else snprintf(error, size, "%s: %s", action, strerror(code));
    }
    return false;
}

static bool read_rtc(rtc_datetime_t * value, char * error, size_t size)
{
    struct rtc_time raw = {0};
    int fd = open(rtc_device_path(), O_RDONLY | O_CLOEXEC);
    if(fd < 0) return fail(error, size, "Open RTC", errno);
    int result = ioctl(fd, RTC_RD_TIME, &raw);
    int saved_errno = errno;
    close(fd);
    if(result < 0) return fail(error, size, "Read RTC", saved_errno);
    if(raw.tm_year < 70 || raw.tm_year > 8099 || raw.tm_mon < 0 || raw.tm_mon > 11)
        return fail(error, size, "RTC returned an invalid date", EINVAL);
    *value = (rtc_datetime_t){raw.tm_year + 1900, raw.tm_mon + 1, raw.tm_mday,
                             raw.tm_hour, raw.tm_min, raw.tm_sec};
    if(!rtc_datetime_valid(value))
        return fail(error, size, "RTC returned an invalid date", EINVAL);
    return true;
}

static bool read_system(rtc_datetime_t * value, struct timespec * now,
                        char * error, size_t size)
{
    struct tm utc;
    if(clock_gettime(CLOCK_REALTIME, now) < 0)
        return fail(error, size, "Read system clock", errno);
    if(gmtime_r(&now->tv_sec, &utc) == NULL)
        return fail(error, size, "Convert system clock", EOVERFLOW);
    if(utc.tm_year < 70 || utc.tm_year > 8099)
        return fail(error, size, "System year must be 1970-9999", ERANGE);
    *value = (rtc_datetime_t){utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
                             utc.tm_hour, utc.tm_min, utc.tm_sec};
    return true;
}

void rtc_backend_read(rtc_status_t * status)
{
    struct timespec now;
    struct tm local;
    int64_t rtc_seconds, system_seconds;
    char system_error[RTC_ERROR_SIZE] = {0};
    if(status == NULL) return;
    memset(status, 0, sizeof(*status));
    status->rtc_available = read_rtc(&status->rtc, status->error, sizeof(status->error));
    status->system_available = read_system(&status->system_utc, &now,
                                           system_error, sizeof(system_error));
    if(status->system_available && localtime_r(&now.tv_sec, &local) != NULL)
        strftime(status->system_local, sizeof(status->system_local),
                 "%Y-%m-%d %H:%M:%S %Z (%z)", &local);
    if(status->system_local[0] == '\0')
        snprintf(status->system_local, sizeof(status->system_local), "--");
    if(!status->system_available && status->error[0] == '\0')
        snprintf(status->error, sizeof(status->error), "%s", system_error);
    if(status->rtc_available && status->system_available &&
       rtc_datetime_to_epoch(&status->rtc, &rtc_seconds) &&
       rtc_datetime_to_epoch(&status->system_utc, &system_seconds))
        status->offset_seconds = rtc_seconds - system_seconds;
}

bool rtc_backend_set(const rtc_datetime_t * value, char * error, size_t size)
{
    struct rtc_time raw = {0};
    if(error != NULL && size > 0) error[0] = '\0';
    if(!rtc_datetime_valid(value))
        return fail(error, size, "Invalid UTC date or time", EINVAL);
    raw.tm_year = value->year - 1900;
    raw.tm_mon = value->month - 1;
    raw.tm_mday = value->day;
    raw.tm_hour = value->hour;
    raw.tm_min = value->minute;
    raw.tm_sec = value->second;
    raw.tm_wday = rtc_datetime_weekday(value);
    raw.tm_isdst = 0;
    raw.tm_yday = value->day - 1;
    for(int month = 1; month < value->month; ++month)
        raw.tm_yday += rtc_days_in_month(value->year, month);

    int fd = open(rtc_device_path(), O_RDWR | O_CLOEXEC);
    if(fd < 0) return fail(error, size, "Open RTC for writing", errno);
    int result = ioctl(fd, RTC_SET_TIME, &raw);
    int saved_errno = errno;
    close(fd);
    if(result < 0) return fail(error, size, "Set RTC", saved_errno);
    return true;
}

bool rtc_backend_system_to_rtc(char * error, size_t size)
{
    rtc_datetime_t value;
    struct timespec now;
    if(error != NULL && size > 0) error[0] = '\0';
    if(!read_system(&value, &now, error, size)) return false;
    return rtc_backend_set(&value, error, size);
}

bool rtc_backend_rtc_to_system(char * error, size_t size)
{
    rtc_datetime_t value;
    int64_t seconds;
    struct timespec now = {0};
    if(error != NULL && size > 0) error[0] = '\0';
    if(!read_rtc(&value, error, size)) return false;
    if(!rtc_datetime_to_epoch(&value, &seconds))
        return fail(error, size, "Invalid RTC date", EINVAL);
    /* Do not silently wrap dates after 2038 on a 32-bit time_t platform. */
    now.tv_sec = (time_t)seconds;
    if((int64_t)now.tv_sec != seconds)
        return fail(error, size, "Date exceeds system clock range", EOVERFLOW);
    if(clock_settime(CLOCK_REALTIME, &now) < 0)
        return fail(error, size, "Set system clock", errno);
    return true;
}
