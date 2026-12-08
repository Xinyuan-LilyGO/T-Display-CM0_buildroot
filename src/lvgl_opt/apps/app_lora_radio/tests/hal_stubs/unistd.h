#ifndef TEST_HAL_UNISTD_H
#define TEST_HAL_UNISTD_H
#include <stddef.h>
#include <sys/types.h>
#include <time.h>
#define close test_hal_close
#define read test_hal_read
#define nanosleep test_hal_nanosleep
int test_hal_close(int fd);
ssize_t test_hal_read(int fd, void * buffer, size_t size);
int test_hal_nanosleep(const struct timespec * time, struct timespec * remaining);
#endif
