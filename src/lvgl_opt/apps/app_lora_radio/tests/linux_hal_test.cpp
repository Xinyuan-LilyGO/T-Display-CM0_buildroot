#include <cassert>
#include <cstdarg>
#include <set>
#include <cstdio>
#include "../src/linux_radio_hal.cpp"

static bool stopping, cancel_sleep, cancel_busy, busy_high;
static unsigned sleeps, polls, transfers, busy_reads, power_offs;
static int next_fd = 100, power_fd;
static std::set<int> descriptors;
int app_shutdown_requested(void) { return stopping; }
int test_hal_open(const char *, int) { descriptors.insert(++next_fd); return next_fd; }
int test_hal_close(int fd) { assert(descriptors.erase(fd) == 1); return 0; }
int test_hal_fcntl(int fd, int, ...) { assert(descriptors.count(fd)); return 0; }
ssize_t test_hal_read(int, void *, size_t) { errno = EAGAIN; return -1; }
int test_hal_poll(struct pollfd *, unsigned long, int) { ++polls; return 0; }
int test_hal_nanosleep(const struct timespec *, struct timespec *) {
    ++sleeps;
    if(cancel_sleep) { stopping = true; errno = EINTR; return -1; }
    return 0;
}
int test_hal_ioctl(int fd, unsigned long command, ...) {
    assert(descriptors.count(fd));
    va_list args; va_start(args, command); void * argument = va_arg(args, void *); va_end(args);
    if(command == GPIO_V2_GET_LINE_IOCTL) {
        auto * req = static_cast<gpio_v2_line_request *>(argument);
        descriptors.insert(++next_fd); req->fd = next_fd;
        if(req->offsets[0] == 13) power_fd = next_fd;
    } else if(command == GPIO_V2_LINE_GET_VALUES_IOCTL) {
        ++busy_reads;
        static_cast<gpio_v2_line_values *>(argument)->bits = busy_high ? 1 : 0;
        if(cancel_busy) stopping = true;
    } else if(command == GPIO_V2_LINE_SET_VALUES_IOCTL) {
        if(fd == power_fd && !static_cast<gpio_v2_line_values *>(argument)->bits) ++power_offs;
    } else if(command == SPI_IOC_MESSAGE(1)) {
        ++transfers;
        return static_cast<spi_ioc_transfer *>(argument)->len;
    }
    return 0;
}
static void reset() {
    assert(descriptors.empty());
    stopping = cancel_sleep = cancel_busy = busy_high = false;
    sleeps = polls = transfers = busy_reads = power_offs = 0;
}
int main() {
    reset();
    {
        LinuxRadioHal hal;
        stopping = true;
        assert(hal.init() != 0 && descriptors.empty()); // No GPIO acquired during exit.
    }
    reset();
    {
        LinuxRadioHal hal;
        cancel_sleep = true;
        assert(hal.init() != 0 && stopping); // Signal during the power-on delay.
        assert(power_offs == 1 && descriptors.empty() && !transfers);
    }
    reset();
    {
        LinuxRadioHal hal; assert(hal.init() == 0);
        busy_high = cancel_busy = true;
        uint8_t out = 0, in = 0;
        assert(hal.spiTransfer(&out, 1, &in) != 0);
        assert(busy_reads == 1 && transfers == 0 && stopping);
        hal.term();
        assert(power_offs == 1 && descriptors.empty());
    }
    reset();
    {
        LinuxRadioHal hal; assert(hal.init() == 0);
        cancel_busy = true; // Exit arrives in a BUSY read that returns LOW.
        uint8_t out = 0, in = 0;
        assert(hal.spiTransfer(&out, 1, &in) != 0);
        assert(busy_reads == 1 && transfers == 0 && stopping);
        hal.term();
        assert(power_offs == 1 && descriptors.empty());
    }
    reset();
    {
        LinuxRadioHal hal; assert(hal.init() == 0);
        unsigned previous = sleeps; cancel_sleep = true;
        hal.delay(10000); // EINTR during reset/TCXO sleep must not retry for 10s.
        assert(stopping && sleeps == previous + 1 && hal.last_error());
        hal.wait_interrupt(10000);
        assert(!polls);
        hal.term();
        assert(power_offs == 1 && descriptors.empty());
    }
    reset();
    {
        LinuxRadioHal hal; assert(hal.init() == 0);
        uint8_t out = 0, in = 0;
        assert(hal.spiTransfer(&out, 1, &in) == 0 && transfers == 1);
        hal.wait_interrupt(0); assert(polls == 1);
        stopping = true;
        assert(hal.last_error()); // Backend sees cancellation before starting new work.
        assert(hal.spiTransfer(&out, 1, &in) != 0 && transfers == 1);
        hal.term();
        assert(power_offs == 1 && descriptors.empty());
    }
    puts("Real Linux HAL cancellation, interrupted delay and power release passed (mock syscalls).");
}
