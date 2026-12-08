#ifndef TEST_HAL_FCNTL_H
#define TEST_HAL_FCNTL_H
#define O_RDONLY 0
#define O_RDWR 2
#define O_CLOEXEC 4
#define O_NONBLOCK 8
#define F_GETFL 1
#define F_SETFL 2
#define F_SETFD 3
#define FD_CLOEXEC 1
#define open test_hal_open
#define fcntl test_hal_fcntl
int test_hal_open(const char * path, int flags);
int test_hal_fcntl(int fd, int command, ...);
#endif
