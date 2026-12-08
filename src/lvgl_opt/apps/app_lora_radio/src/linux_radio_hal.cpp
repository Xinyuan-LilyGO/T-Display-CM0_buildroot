#include "radio_hal.h"
#include "app_shutdown.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <climits>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/gpio.h>
#include <linux/spi/spidev.h>

namespace {
class LinuxRadioHal final : public RadioLibHal {
    int spi = -1, reset = -1, busy = -1, power = -1, irq = -1;
    void (*irq_callback)() = nullptr;
    int error = 0;
    char message[128] = {};
    RadioLibTime_t busy_start = 0;
    bool busy_waiting = false;
    static constexpr uint32_t speed = 1000000;

    int16_t fail(const char * operation, int cause = errno) {
        if(!error) {
            error = RADIOLIB_ERR_HAL(cause ? cause : EIO);
            std::snprintf(message, sizeof(message), "%s: %s", operation,
                          std::strerror(cause ? cause : EIO));
        }
        return static_cast<int16_t>(error);
    }

    bool cancelled() {
        if(!app_shutdown_requested()) return false;
        fail("Radio operation cancelled for exit", ECANCELED);
        return true;
    }

    int request_line(const char * path, unsigned offset, bool output) {
        if(cancelled() || error) return -1;
        int chip = open(path, O_RDONLY | O_CLOEXEC);
        if(chip < 0) { fail(path); return -1; }
#if defined(GPIO_V2_GET_LINE_IOCTL)
        gpio_v2_line_request request{};
        request.offsets[0] = offset;
        request.num_lines = 1;
        request.config.flags = output ? GPIO_V2_LINE_FLAG_OUTPUT : GPIO_V2_LINE_FLAG_INPUT;
        if(output) {
            request.config.num_attrs = 1;
            request.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
            request.config.attrs[0].attr.values = 1;
            request.config.attrs[0].mask = 1;
        }
        std::strcpy(request.consumer, "lora_radio");
        int result = ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &request);
#else
        gpiohandle_request request{};
        request.lineoffsets[0] = offset;
        request.lines = 1;
        request.flags = output ? GPIOHANDLE_REQUEST_OUTPUT : GPIOHANDLE_REQUEST_INPUT;
        request.default_values[0] = output ? 1 : 0;
        std::strcpy(request.consumer_label, "lora_radio");
        int result = ioctl(chip, GPIO_GET_LINEHANDLE_IOCTL, &request);
#endif
        int cause = errno;
        close(chip);
        if(result < 0) {
            char context[64];
            std::snprintf(context, sizeof(context), "%s line %u", path, offset);
            fail(context, cause);
            return -1;
        }
        return request.fd;
    }

    void write_line(int fd, bool high) {
#if defined(GPIO_V2_GET_LINE_IOCTL)
        gpio_v2_line_values values{};
        values.bits = high ? 1 : 0;
        values.mask = 1;
        if(ioctl(fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &values) < 0) fail("GPIO write");
#else
        gpiohandle_data values{};
        values.values[0] = high ? 1 : 0;
        if(ioctl(fd, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &values) < 0) fail("GPIO write");
#endif
    }

    int request_irq(uint32_t mode) {
        const char * chip_path = std::getenv("LORA_RADIO_IRQ_CHIP");
        if(!chip_path || !*chip_path) chip_path = "/dev/gpiochip0";
        const char * line_text = std::getenv("LORA_RADIO_IRQ_LINE");
        // Schematic: LORA_IRQ = BCM GPIO25 (same chip as BUSY24 and RESET7).
        if(!line_text || !*line_text) line_text = "25";
        char * end = nullptr;
        errno = 0;
        unsigned long offset = std::strtoul(line_text, &end, 10);
        if(errno || *end || line_text[0] == '-' || offset > UINT_MAX) {
            fail("Invalid LORA_RADIO_IRQ_LINE", EINVAL);
            return -1;
        }
        int chip = open(chip_path, O_RDONLY | O_CLOEXEC);
        if(chip < 0) { fail(chip_path); return -1; }
#if defined(GPIO_V2_GET_LINE_IOCTL)
        gpio_v2_line_request request{};
        request.offsets[0] = static_cast<uint32_t>(offset);
        request.num_lines = 1;
        request.event_buffer_size = 16;
        request.config.flags = GPIO_V2_LINE_FLAG_INPUT |
            (mode == GpioInterruptRising ? GPIO_V2_LINE_FLAG_EDGE_RISING : GPIO_V2_LINE_FLAG_EDGE_FALLING);
        std::strcpy(request.consumer, "lora_radio_irq");
        int result = ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &request);
#else
        gpioevent_request request{};
        request.lineoffset = static_cast<uint32_t>(offset);
        request.handleflags = GPIOHANDLE_REQUEST_INPUT;
        request.eventflags = mode == GpioInterruptRising ? GPIOEVENT_REQUEST_RISING_EDGE : GPIOEVENT_REQUEST_FALLING_EDGE;
        std::strcpy(request.consumer_label, "lora_radio_irq");
        int result = ioctl(chip, GPIO_GET_LINEEVENT_IOCTL, &request);
#endif
        int cause = errno;
        close(chip);
        if(result < 0) {
            char context[80];
            std::snprintf(context, sizeof(context), "IRQ %s line %lu", chip_path, offset);
            fail(context, cause);
            return -1;
        }
        int flags = fcntl(request.fd, F_GETFL);
        if(flags < 0 || fcntl(request.fd, F_SETFL, flags | O_NONBLOCK) < 0 ||
           fcntl(request.fd, F_SETFD, FD_CLOEXEC) < 0) {
            fail("IRQ event descriptor");
            close(request.fd);
            return -1;
        }
        return request.fd;
    }

public:
    LinuxRadioHal() : RadioLibHal(0, 1, 0, 1, 1, 2) {}
    int last_error() { cancelled(); return error; }
    const char * last_message() const { return message; }

    int16_t init() override {
        if(cancelled()) return static_cast<int16_t>(error);
        if(spi >= 0 && !error) return 0;
        term();
        if(cancelled()) return static_cast<int16_t>(error);
        error = 0;
        message[0] = '\0';
        busy_waiting = false;
        power = request_line("/dev/gpiochip1", 13, true);
        if(power >= 0) {
            delay(10);
            reset = request_line("/dev/gpiochip0", radio_reset_pin, true);
        }
        if(reset >= 0) busy = request_line("/dev/gpiochip0", radio_busy_pin, false);
        if(busy >= 0) spiBegin();
        if(error) term();
        return static_cast<int16_t>(error);
    }

    int16_t term() override {
        detachInterrupt(radio_irq_pin);
        if(power >= 0) write_line(power, false);
        spiEnd();
        for(int * fd : {&reset, &busy, &power}) {
            if(*fd >= 0) { close(*fd); *fd = -1; }
        }
        busy_waiting = false;
        return static_cast<int16_t>(error);
    }

    void pinMode(uint32_t, uint32_t) override {} // Line directions are requested in init().
    void digitalWrite(uint32_t pin, uint32_t value) override {
        if(pin == radio_reset_pin && !cancelled() && !error) write_line(reset, value != 0);
    }
    uint32_t digitalRead(uint32_t pin) override {
        if(pin != radio_busy_pin || cancelled() || error) return 0;
#if defined(GPIO_V2_GET_LINE_IOCTL)
        gpio_v2_line_values values{};
        values.mask = 1;
        if(ioctl(busy, GPIO_V2_LINE_GET_VALUES_IOCTL, &values) < 0) { fail("BUSY read"); return 0; }
        bool high = (values.bits & 1) != 0;
#else
        gpiohandle_data values{};
        if(ioctl(busy, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &values) < 0) { fail("BUSY read"); return 0; }
        bool high = values.values[0] != 0;
#endif
        if(!high) busy_waiting = false;
        else if(!busy_waiting) { busy_start = millis(); busy_waiting = true; }
        else if(millis() - busy_start >= 3000) {
            /* Some library calibration loops have no deadline. Latch the error
             * and let them exit; subsequent SPI calls return this failure. */
            fail("LR2021 BUSY timeout", ETIMEDOUT);
            return 0;
        }
        return high ? 1 : 0;
    }
    void attachInterrupt(uint32_t pin, void (*callback)(void), uint32_t mode) override {
        if(cancelled() || error) return;
        if(pin != radio_irq_pin || !callback ||
           (mode != GpioInterruptRising && mode != GpioInterruptFalling)) {
            fail("Invalid radio IRQ registration", EINVAL);
            return;
        }
        detachInterrupt(pin);
        irq = request_irq(mode);
        if(irq >= 0) irq_callback = callback;
    }
    void detachInterrupt(uint32_t pin) override {
        if(pin != radio_irq_pin) return;
        irq_callback = nullptr;
        if(irq >= 0) { close(irq); irq = -1; }
    }
    void wait_interrupt(uint32_t timeout_ms) {
        if(cancelled()) return;
        // Even offline, sleep for the LVGL deadline instead of busy looping.
        pollfd event{irq, POLLIN, 0};
        int timeout = timeout_ms > static_cast<uint32_t>(INT_MAX) ? INT_MAX : static_cast<int>(timeout_ms);
        int result = poll(&event, irq >= 0 ? 1 : 0, timeout);
        if(result < 0) {
            if(errno != EINTR) fail("IRQ wait");
            return; // Let SIGINT/SIGTERM return control to main immediately.
        }
        if(!result) return;
        if(event.revents & (POLLERR | POLLHUP | POLLNVAL)) { fail("IRQ device disconnected", EIO); return; }
        if(!(event.revents & POLLIN)) return;
        // Consume a bounded batch; coalesce notifications in the backend.
        for(unsigned i = 0; i < 64 && !cancelled(); ++i) {
#if defined(GPIO_V2_GET_LINE_IOCTL)
            gpio_v2_line_event edge{};
#else
            gpioevent_data edge{};
#endif
            ssize_t count = read(irq, &edge, sizeof(edge));
            if(count < 0) {
                if(errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return;
                fail("IRQ event read");
                return;
            }
            if(count != static_cast<ssize_t>(sizeof(edge))) { fail("Short IRQ event", EIO); return; }
            if(irq_callback) irq_callback();
        }
    }
    void delay(RadioLibTime_t ms) override {
        while(ms > 0 && !cancelled()) {
            RadioLibTime_t part = ms > 100 ? 100 : ms;
            delayMicroseconds(part * 1000);
            ms -= part;
        }
    }
    void delayMicroseconds(RadioLibTime_t us) override {
        if(cancelled()) return;
        timespec request{static_cast<time_t>(us / 1000000), static_cast<long>((us % 1000000) * 1000)};
        while(nanosleep(&request, &request) < 0 && errno == EINTR && !cancelled()) {}
    }
    RadioLibTime_t millis() override {
        return static_cast<RadioLibTime_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    RadioLibTime_t micros() override {
        return static_cast<RadioLibTime_t>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    long pulseIn(uint32_t, uint32_t, RadioLibTime_t) override { return 0; }
    int16_t spiBegin() override {
        if(cancelled()) return static_cast<int16_t>(error);
        if(error || spi >= 0) return static_cast<int16_t>(error);
        spi = open("/dev/spidev0.0", O_RDWR | O_CLOEXEC);
        if(spi < 0) return fail("/dev/spidev0.0");
        uint8_t mode = SPI_MODE_0, bits = 8;
        uint32_t clock = speed;
        if(ioctl(spi, SPI_IOC_WR_MODE, &mode) < 0 ||
           ioctl(spi, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0 ||
           ioctl(spi, SPI_IOC_WR_MAX_SPEED_HZ, &clock) < 0) return fail("SPI configuration");
        return 0;
    }
    void spiBeginTransaction() override {}
    int16_t spiTransfer(uint8_t * out, size_t size, uint8_t * in) override {
        if(in) std::memset(in, 0, size);
        if(cancelled() || error) return static_cast<int16_t>(error);
        /* Allow BUSY to assert after the previous NSS edge (two-frame reads). */
        delayMicroseconds(20);
        while(digitalRead(radio_busy_pin)) delayMicroseconds(50);
        // A signal can arrive inside the final GPIO read, even when BUSY is LOW.
        if(cancelled() || error) return static_cast<int16_t>(error);
        spi_ioc_transfer transfer{};
        transfer.tx_buf = reinterpret_cast<uintptr_t>(out);
        transfer.rx_buf = reinterpret_cast<uintptr_t>(in);
        transfer.len = static_cast<uint32_t>(size);
        transfer.speed_hz = speed;
        transfer.bits_per_word = 8;
        int result = ioctl(spi, SPI_IOC_MESSAGE(1), &transfer);
        if(result < 0) return fail("SPI transfer");
        if(static_cast<size_t>(result) != size) return fail("Short SPI transfer", EIO);
        return 0;
    }
    void spiEndTransaction() override {}
    int16_t spiEnd() override {
        if(spi >= 0) { close(spi); spi = -1; }
        return 0;
    }
    void yield() override { delayMicroseconds(50); }
};

LinuxRadioHal & board() { static LinuxRadioHal instance; return instance; }
}

RadioLibHal & radio_hal() { return board(); }
int radio_hal_error() { return board().last_error(); }
const char * radio_hal_error_message() { return board().last_message(); }
void radio_hal_wait_interrupt(uint32_t timeout_ms) { board().wait_interrupt(timeout_ms); }
