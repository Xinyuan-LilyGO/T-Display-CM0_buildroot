#include <assert.h>
#include <stdio.h>
#include "rtc_time.h"

int main(void)
{
    const struct {
        rtc_datetime_t date;
        int64_t seconds;
        int weekday;
    } cases[] = {
        {{1970, 1, 1, 0, 0, 0}, INT64_C(0), 4},
        {{2000, 2, 29, 12, 34, 56}, INT64_C(951827696), 2},
        {{2024, 2, 29, 0, 0, 0}, INT64_C(1709164800), 4},
        {{2038, 1, 19, 3, 14, 8}, INT64_C(2147483648), 2},
        {{2100, 3, 1, 0, 0, 0}, INT64_C(4107542400), 1},
        {{9999, 12, 31, 23, 59, 59}, INT64_C(253402300799), 5}
    };
    for(size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        int64_t seconds = -1;
        assert(rtc_datetime_to_epoch(&cases[i].date, &seconds));
        assert(seconds == cases[i].seconds);
        assert(rtc_datetime_weekday(&cases[i].date) == cases[i].weekday);
    }
    const rtc_datetime_t invalid[] = {
        {2023, 2, 29, 0, 0, 0}, {2100, 2, 29, 0, 0, 0},
        {2024, 4, 31, 0, 0, 0}, {2024, 0, 1, 0, 0, 0},
        {2024, 13, 1, 0, 0, 0}, {2024, 1, 0, 0, 0, 0},
        {1969, 12, 31, 0, 0, 0}, {10000, 1, 1, 0, 0, 0},
        {2024, 1, 1, 24, 0, 0}, {2024, 1, 1, 0, 60, 0},
        {2024, 1, 1, 0, 0, 60}, {2024, 1, 1, -1, 0, 0}
    };
    for(size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        int64_t seconds;
        assert(!rtc_datetime_valid(&invalid[i]));
        assert(!rtc_datetime_to_epoch(&invalid[i], &seconds));
        assert(rtc_datetime_weekday(&invalid[i]) == -1);
    }
    assert(!rtc_datetime_valid(NULL));
    assert(!rtc_datetime_to_epoch(&cases[0].date, NULL));
    assert(rtc_days_in_month(2000, 2) == 29);
    assert(rtc_days_in_month(2100, 2) == 28);
    puts("RTC calendar tests passed.");
    return 0;
}
