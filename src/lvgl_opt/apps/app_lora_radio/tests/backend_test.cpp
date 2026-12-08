#include "lora_backend.h"
#include "fake_radio_hal.h"
#include "modules/LR2021/LR2021.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>

static lora_snapshot_t snapshot() { lora_snapshot_t s; lora_backend_get_snapshot(&s); return s; }

int main() {
    lora_config_t config{915, 500, 7, 7, 2};
    fake::fail_init = true;
    assert(lora_backend_init(&config) != 0);
    assert(!snapshot().configured && !fake::powered);
    fake::fail_init = false;
    assert(lora_backend_apply_config(&config) == 0);
    assert(snapshot().state == LORA_STATE_READY);
    assert(fake::interrupt_attached);
    // begin() must configure the wired DIO as an IRQ output, before RX/TX.
    const fake::Bytes dio11_irq{0x01, 0x12, 11, 0x11};
    assert(std::find(fake::commands.begin(), fake::commands.end(), dio11_irq) != fake::commands.end());
    // Assert the real driver sends MHz/kHz converted into the required integer Hz.
    assert(fake::last(0x0200) == fake::Bytes({0x02, 0x00, 0x36, 0x89, 0xCA, 0xC0}));
    assert(fake::last(0x0223) == fake::Bytes({0x02, 0x23, 0x12}));
    assert(fake::last(0x0220) == fake::Bytes({0x02, 0x20, 0x76, 0x30}));
    assert(fake::last(0x0221) == fake::Bytes({0x02, 0x21, 0, 8, 255, 2}));
    assert(fake::last(0x0113) == fake::Bytes({0x01, 0x13, 6, 8}));
    assert(lora_backend_send("qwe789") == 0);
    assert((fake::tx_launch_mask & RADIOLIB_LR2021_IRQ_CMD_ERROR) != 0);
    assert(fake::last(2) == fake::Bytes({0, 2, 'q', 'w', 'e', '7', '8', '9', '#', '1'}));
    assert(lora_backend_apply_config(&config) == -2);
    assert(lora_backend_start_receive() == -2);
    size_t transfers = fake::spi_transfers;
    lora_backend_poll();
    assert(fake::spi_transfers == transfers); // No status read before its deadline.
    RadioLibTime_t before = fake::now;
    fake::raise_irq(RADIOLIB_LR2021_IRQ_TX_DONE);
    lora_backend_wait(250); // The GPIO edge wakes the main loop before the UI timer.
    assert(fake::now == before && fake::interrupt_callbacks > 0);
    assert(snapshot().tx_count == 1 && snapshot().state == LORA_STATE_SENDING);
    assert(std::strcmp(snapshot().last_tx, "qwe789#1") == 0);
    assert(lora_backend_cancel_send() == 0);
    assert(snapshot().tx_count == 1);
    assert(lora_backend_start_receive() == 0);
    assert((fake::rx_launch_mask & RADIOLIB_LR2021_IRQ_LORA_HDR_CRC_ERROR) != 0);
    assert(fake::last(RADIOLIB_LR2021_CMD_SET_RX) == fake::Bytes({0x02, 0x0C, 0, 0, 0}));
    transfers = fake::spi_transfers;
    lora_backend_wait(250);
    lora_backend_poll();
    assert(fake::spi_transfers > transfers); // Active RX checks status even without GPIO.
    assert((fake::irq_mask & RADIOLIB_LR2021_IRQ_LORA_HDR_CRC_ERROR) != 0);
    assert((fake::irq_mask & RADIOLIB_LR2021_IRQ_LEN_ERROR) != 0);
    fake::packet = fake::Bytes(255, 'x');
    fake::packet[1] = 0;
    fake::raise_irq(RADIOLIB_LR2021_IRQ_RX_DONE);
    lora_backend_poll();
    assert(fake::drained == 255 && snapshot().rx_count == 1);
    assert(snapshot().last_rx[1] == '.' && std::strlen(snapshot().last_rx) == 127);
    assert(snapshot().rssi_dbm == -80 && snapshot().snr_db == 7);
    assert(snapshot().state == LORA_STATE_RECEIVING);
    fake::raise_irq(RADIOLIB_LR2021_IRQ_RX_DONE | RADIOLIB_LR2021_IRQ_CRC_ERROR);
    lora_backend_poll();
    assert(snapshot().rx_count == 1 && snapshot().last_error == RADIOLIB_ERR_CRC_MISMATCH);
    assert(snapshot().state == LORA_STATE_RECEIVING);
    fake::packet.clear(); fake::raise_irq(RADIOLIB_LR2021_IRQ_RX_DONE);
    lora_backend_poll();
    assert(snapshot().rx_count == 2 && snapshot().last_error == 0);
    assert(std::strcmp(snapshot().last_rx, "<empty packet>") == 0);
    fake::raise_irq(RADIOLIB_LR2021_IRQ_TIMEOUT);
    lora_backend_poll();
    assert(snapshot().state == LORA_STATE_RECEIVING);
    fake::raise_irq(RADIOLIB_LR2021_IRQ_LORA_HDR_CRC_ERROR); // No RX_DONE for an invalid header.
    lora_backend_wait(250);
    assert(snapshot().last_error == RADIOLIB_ERR_LORA_HEADER_DAMAGED);
    assert(snapshot().state == LORA_STATE_RECEIVING);
    // A queued completion from a cancelled RX must not complete the next TX.
    fake::raise_irq(RADIOLIB_LR2021_IRQ_RX_DONE);
    assert(lora_backend_stop_receive() == 0);
    assert(lora_backend_send("timeout") == 0);
    lora_backend_poll();
    assert(snapshot().tx_count == 1);
    for(unsigned i = 0; i < 100 && snapshot().state == LORA_STATE_SENDING; ++i)
        lora_backend_wait(120000); // Polling must not extend the TX watchdog.
    assert(fake::last_wait < 120000);
    assert(snapshot().last_error == RADIOLIB_ERR_TX_TIMEOUT && snapshot().tx_count == 1);
    assert(lora_backend_send("retry") == 0);
    fake::raise_irq(RADIOLIB_LR2021_IRQ_TX_DONE);
    assert(lora_backend_cancel_send() == 0 && snapshot().tx_count == 2);
    config.frequency_mhz = 2450;
    assert(lora_backend_apply_config(&config) == 0);
    assert(fake::last(0x0200) == fake::Bytes({0x02, 0x00, 0x92, 0x08, 0x08, 0x80}));
    config.frequency_mhz = std::numeric_limits<float>::quiet_NaN();
    auto count = fake::commands.size();
    assert(lora_backend_apply_config(&config) == RADIOLIB_ERR_INVALID_FREQUENCY);
    assert(fake::commands.size() == count);
    assert(lora_backend_start_receive() == 0);
    fake::fail_spi = true;
    fake::raise_irq(RADIOLIB_LR2021_IRQ_RX_DONE);
    lora_backend_poll();
    assert(snapshot().state == LORA_STATE_ERROR && !snapshot().configured && !fake::powered);
    assert(lora_backend_send("blocked") == -2);
    fake::fail_spi = false;
    config.frequency_mhz = 433;
    assert(lora_backend_apply_config(&config) == 0);
    assert(lora_backend_start_receive() == 0);
    fake::raise_irq(RADIOLIB_LR2021_IRQ_CMD_ERROR);
    lora_backend_poll();
    assert(!snapshot().configured && !fake::powered);
    assert(lora_backend_apply_config(&config) == 0);
    fake::fail_irq_wait = true;
    lora_backend_wait(250);
    assert(!snapshot().configured && !fake::interrupt_attached && !fake::powered);
    fake::fail_irq_wait = false;
    fake::fail_irq_attach = true;
    assert(lora_backend_apply_config(&config) != 0);
    assert(!snapshot().configured && !fake::powered && !fake::interrupt_attached);
    fake::fail_irq_attach = false;
    assert(lora_backend_apply_config(&config) == 0);
    lora_backend_deinit();
    lora_backend_deinit();
    assert(snapshot().state == LORA_STATE_OFFLINE && !fake::powered && !fake::interrupt_attached);
    puts("RadioLib IRQ wakeup, bounded active status checks, masks, cancellation, watchdog, GPIO recovery and TX/RX passed.");
}
