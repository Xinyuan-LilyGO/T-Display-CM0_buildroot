// Exercise the real RadioLib Module stream path with a failing HAL. Transfer errors
// must release CS/the transaction, preserve the caller's RX buffer, and skip status
// decoding. The upstream 8.0.0 implementation fails these checks.
#include <Module.h>
#include <cstdio>
#include <cstring>

struct TestHal : RadioLibHal {
    TestHal() : RadioLibHal(0, 1, 0, 1, 2, 3) {}
    int16_t result = RADIOLIB_ERR_SPI_WRITE_FAILED;
    unsigned started = 0, ended = 0, waits = 0, reads = 0;
    uint32_t cs = 1;
    void pinMode(uint32_t, uint32_t) override {}
    void digitalWrite(uint32_t, uint32_t value) override { cs = value; }
    uint32_t digitalRead(uint32_t) override { ++reads; return 0; }
    void attachInterrupt(uint32_t, void (*)(), uint32_t) override {}
    void detachInterrupt(uint32_t) override {}
    void delay(RadioLibTime_t) override { ++waits; }
    void delayMicroseconds(RadioLibTime_t) override { ++waits; }
    RadioLibTime_t millis() override { return 0; }
    RadioLibTime_t micros() override { return 0; }
    long pulseIn(uint32_t, uint32_t, RadioLibTime_t) override { return 0; }
    int16_t spiBegin() override { return 0; }
    int16_t spiEnd() override { return 0; }
    void spiBeginTransaction() override { ++started; }
    void spiEndTransaction() override { ++ended; }
    int16_t spiTransfer(uint8_t *, size_t size, uint8_t *in) override
    {
        memset(in, 0x5a, size);
        return result;
    }
};

static unsigned parsed = 0;
static int16_t parseStatus(uint8_t) { ++parsed; return RADIOLIB_ERR_NONE; }

int main()
{
    for (unsigned scenario = 0; scenario < 4; ++scenario) {
        TestHal hal;
        Module module(&hal, 8, 25, 7, 24);
        module.spiConfig.parseStatusCb = parseStatus;
        const uint8_t cmd[] = {0x12, 0x34}, tx[] = {1, 2};
        uint8_t rx[] = {0xa5, 0xa5};
        const bool write = (scenario & 1), wait = (scenario & 2);
        parsed = 0;
        int16_t result = module.SPItransferStream(cmd, 2, write, tx, rx, 2, wait);
        if (result != RADIOLIB_ERR_SPI_WRITE_FAILED || parsed != 0 || hal.waits != 0 ||
            hal.reads != (wait ? 1u : 0u) || hal.cs != 1 || hal.started != 1 || hal.ended != 1 ||
            rx[0] != 0xa5 || rx[1] != 0xa5) {
            puts("FAIL: stream transfer error was ignored or consumed invalid response");
            return 1;
        }
        hal.result = RADIOLIB_ERR_NONE;
        result = module.SPItransferStream(cmd, 2, write, tx, rx, 2, wait);
        if (result != 0 || parsed != 1 || hal.cs != 1 || hal.ended != 2 || (!write && rx[0] != 0x5a))
            return 2;
        hal.result = RADIOLIB_ERR_SPI_WRITE_FAILED;
        if (module.SPIreadStream(cmd, 2, rx, 2, false, false) != hal.result ||
            module.SPIwriteStream(cmd, 2, tx, 2, false, false) != hal.result)
            return 3;
    }
    puts("SPI stream: read/write errors, cleanup, RX buffer and success path PASS");
}
