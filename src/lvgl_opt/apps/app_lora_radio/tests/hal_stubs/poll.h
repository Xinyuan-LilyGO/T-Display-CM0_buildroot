#ifndef TEST_HAL_POLL_H
#define TEST_HAL_POLL_H
struct pollfd { int fd; short events; short revents; };
#define POLLIN 1
#define POLLERR 8
#define POLLHUP 16
#define POLLNVAL 32
#define poll test_hal_poll
int test_hal_poll(struct pollfd * fds, unsigned long count, int timeout);
#endif
