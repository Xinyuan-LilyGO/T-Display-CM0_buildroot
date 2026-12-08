#include "fake_radio_hal.h"
#include "modules/LR2021/LR2021.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <stdexcept>

namespace fake {
bool complete_tx_on_standby = false;
uint32_t tx_launch_mask = 0, rx_launch_mask = 0;
std::vector<Bytes> commands;
Bytes packet;
Bytes tx_fifo, rx_fifo;
uint16_t reject_command = 0;
bool reject_status = false, packet_read_while_receiving = false, receiving = false;
uint32_t irq;
bool fail_init = false, fail_spi = false, powered = false;
bool fail_irq_attach = false, fail_irq_wait = false, interrupt_attached = false;
bool suppress_irq_edges = false;
RadioLibTime_t now = 0;
size_t drained = 0, spi_transfers = 0, interrupt_callbacks = 0;
uint32_t last_wait = 0, irq_mask = 0;
unsigned queued_edges = 0;
bool irq_high = false;
void (*callback)() = nullptr;
void update_irq_line() {
    bool high = (irq & irq_mask) != 0;
    if(high && !irq_high && interrupt_attached && !suppress_irq_edges) ++queued_edges;
    irq_high = high;
}
void raise_irq(uint32_t flags) {
    if(flags & RADIOLIB_LR2021_IRQ_RX_DONE) rx_fifo.insert(rx_fifo.end(), packet.begin(), packet.end());
    if(flags & RADIOLIB_LR2021_IRQ_TX_DONE) tx_fifo.clear();
    irq |= flags;
    update_irq_line();
}
void queue_edge() { if(interrupt_attached) ++queued_edges; }
const Bytes & last(uint16_t opcode) {
    for(auto i = commands.rbegin(); i != commands.rend(); ++i)
        if(i->size() >= 2 && (((*i)[0] << 8) | (*i)[1]) == opcode) return *i;
    throw std::runtime_error("Missing SPI command " + std::to_string(opcode));
}
}
namespace {
int io_error = 0;
class FakeHal : public RadioLibHal {
    uint16_t pending = 0;
    uint8_t modem = RADIOLIB_LR2021_PACKET_TYPE_LORA;
public:
    FakeHal() : RadioLibHal(0, 1, 0, 1, 1, 2) {}
    int16_t init() override {
        io_error = fake::fail_init ? RADIOLIB_ERR_HAL(13) : 0;
        fake::powered = !io_error;
        pending = 0;
        fake::irq = 0;
        fake::irq_mask = 0;
        fake::irq_high = false;
        fake::queued_edges = 0;
        fake::tx_fifo.clear(); fake::rx_fifo.clear(); fake::receiving = false;
        return static_cast<int16_t>(io_error);
    }
    int16_t term() override { detachInterrupt(radio_irq_pin); fake::powered = false; return 0; }
    void pinMode(uint32_t, uint32_t) override {}
    void digitalWrite(uint32_t, uint32_t) override {}
    uint32_t digitalRead(uint32_t) override { return 0; }
    void attachInterrupt(uint32_t pin, void (*callback)(void), uint32_t mode) override {
        assert(pin == radio_irq_pin && mode == GpioInterruptRising && callback);
        if(fake::fail_irq_attach) { io_error = RADIOLIB_ERR_HAL(16); return; }
        fake::interrupt_attached = true;
        fake::callback = callback;
    }
    void detachInterrupt(uint32_t pin) override {
        assert(pin == radio_irq_pin);
        fake::interrupt_attached = false;
        fake::callback = nullptr;
        fake::queued_edges = 0;
    }
    void delay(RadioLibTime_t ms) override { fake::now += ms; }
    void delayMicroseconds(RadioLibTime_t) override {}
    RadioLibTime_t millis() override { return fake::now; }
    RadioLibTime_t micros() override { return fake::now * 1000; }
    long pulseIn(uint32_t, uint32_t, RadioLibTime_t) override { return 0; }
    int16_t spiBegin() override { return 0; }
    int16_t spiEnd() override { return 0; }
    void spiBeginTransaction() override {}
    void spiEndTransaction() override {}
    int16_t spiTransfer(uint8_t * out, size_t size, uint8_t * in) override {
        ++fake::spi_transfers;
        std::memset(in, 0, size);
        if(fake::fail_spi) io_error = RADIOLIB_ERR_HAL(5);
        if(io_error) return static_cast<int16_t>(io_error);
        assert(fake::powered);
        if(size) in[0] = 0x04; // Command OK, as encoded by the chip protocol.
        if(size >= 2 && (out[0] || out[1])) {
            fake::commands.emplace_back(out, out + size);
            uint16_t opcode = static_cast<uint16_t>((out[0] << 8) | out[1]);
            if(opcode == fake::reject_command) { in[0] = 0x02; pending = 0; return 0; }
            if(opcode == RADIOLIB_LR2021_CMD_SET_RX) {
                fake::receiving = true;
                fake::rx_launch_mask = fake::irq_mask;
            }
            if(opcode == RADIOLIB_LR2021_CMD_SET_TX) fake::tx_launch_mask = fake::irq_mask;
            if(opcode == RADIOLIB_LR2021_CMD_SET_STANDBY) {
                fake::receiving = false;
                if(fake::complete_tx_on_standby) {
                    fake::complete_tx_on_standby = false;
                    fake::raise_irq(RADIOLIB_LR2021_IRQ_TX_DONE);
                }
            }
            if(opcode == RADIOLIB_LR2021_CMD_CLEAR_RX_FIFO) fake::rx_fifo.clear();
            if(opcode == RADIOLIB_LR2021_CMD_CLEAR_TX_FIFO) fake::tx_fifo.clear();
            if(opcode == RADIOLIB_LR2021_CMD_WRITE_TX_FIFO)
                fake::tx_fifo.insert(fake::tx_fifo.end(), out + 2, out + size);
            if((opcode == RADIOLIB_LR2021_CMD_GET_LORA_PACKET_STATUS || opcode == RADIOLIB_LR2021_CMD_READ_RX_FIFO) && fake::receiving)
                fake::packet_read_while_receiving = true;
            if(opcode == RADIOLIB_LR2021_CMD_SET_PACKET_TYPE) modem = out[2];
            if(opcode == RADIOLIB_LR2021_CMD_CLEAR_IRQ) {
                uint32_t clear = uint32_t(out[2]) << 24 | uint32_t(out[3]) << 16 | uint32_t(out[4]) << 8 | out[5];
                fake::irq &= ~clear;
                fake::update_irq_line();
            }
            if(opcode == RADIOLIB_LR2021_CMD_SET_DIO_IRQ_CONFIG) {
                // The board's IRQ wire is on chip DIO11, not host GPIO25/DIO9.
                assert(size == 7 && out[2] == 11);
                fake::irq_mask = uint32_t(out[3]) << 24 | uint32_t(out[4]) << 16 | uint32_t(out[5]) << 8 | out[6];
                fake::update_irq_line();
            }
            if(opcode == RADIOLIB_LR2021_CMD_READ_RX_FIFO) {
                size_t count = std::min(fake::rx_fifo.size(), size - 2);
                std::copy_n(fake::rx_fifo.begin(), count, in + 2);
                fake::rx_fifo.erase(fake::rx_fifo.begin(), fake::rx_fifo.begin() + count);
                fake::drained = count;
            }
            switch(opcode) {
                case RADIOLIB_LR2021_CMD_GET_VERSION:
                case RADIOLIB_LR2021_CMD_GET_PACKET_TYPE:
                case RADIOLIB_LR2021_CMD_GET_RX_PKT_LENGTH:
                case RADIOLIB_LR2021_CMD_GET_LORA_PACKET_STATUS:
                case RADIOLIB_LR2021_CMD_READ_REG_MEM_32:
                case RADIOLIB_LR2021_CMD_GET_ERRORS:
                    pending = opcode;
                    break;
                default: pending = 0;
            }
        } else {
            if(!pending && size == 6 && fake::reject_status) { in[0] = 0x02; return 0; }
            if(pending == RADIOLIB_LR2021_CMD_GET_VERSION && size >= 4) { in[2] = 1; in[3] = 0x18; }
            else if(pending == RADIOLIB_LR2021_CMD_GET_PACKET_TYPE && size >= 3) in[2] = modem;
            else if(pending == RADIOLIB_LR2021_CMD_GET_RX_PKT_LENGTH && size >= 4) {
                in[2] = uint8_t(fake::packet.size() >> 8); in[3] = uint8_t(fake::packet.size());
            } else if(pending == RADIOLIB_LR2021_CMD_GET_LORA_PACKET_STATUS && size >= 8) {
                in[2] = 0x13; in[3] = uint8_t(fake::packet.size()); in[4] = 28; in[5] = 80; in[6] = 82;
            } else if(!pending && size >= 6) {
                in[2] = uint8_t(fake::irq >> 24); in[3] = uint8_t(fake::irq >> 16);
                in[4] = uint8_t(fake::irq >> 8); in[5] = uint8_t(fake::irq);
            }
            pending = 0;
        }
        return 0;
    }
};
FakeHal & board() { static FakeHal instance; return instance; }
}
RadioLibHal & radio_hal() { return board(); }
int radio_hal_error() { return io_error; }
const char * radio_hal_error_message() { return "Simulated GPIO/SPI failure"; }
void radio_hal_wait_interrupt(uint32_t timeout_ms) {
    fake::last_wait = timeout_ms;
    if(fake::interrupt_attached && fake::fail_irq_wait) { io_error = RADIOLIB_ERR_HAL(5); return; }
    if(fake::queued_edges && fake::callback) {
        unsigned count = fake::queued_edges;
        fake::queued_edges = 0;
        while(count--) { ++fake::interrupt_callbacks; fake::callback(); }
    } else {
        fake::now += timeout_ms;
    }
}
