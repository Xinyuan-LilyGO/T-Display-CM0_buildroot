#include "lora_backend.h"
#include "fake_radio_hal.h"
#include "modules/LR2021/LR2021.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

static lora_snapshot_t snapshot() { lora_snapshot_t s; lora_backend_get_snapshot(&s); return s; }
static size_t commands(uint16_t opcode) {
    return static_cast<size_t>(std::count_if(fake::commands.begin(), fake::commands.end(), [opcode](const auto & command) {
        return command.size() >= 2 && (command[0] << 8 | command[1]) == opcode;
    }));
}
static void failed() {
    assert(snapshot().state == LORA_STATE_ERROR && !snapshot().configured);
    assert(!fake::powered && !fake::interrupt_attached);
}
int main(int argc, char ** argv) {
    assert(argc == 2);
    const std::string test = argv[1];
    lora_config_t config{915, 500, 7, 7, 2};
    if(test == "switch_error") {
        fake::reject_command = RADIOLIB_LR2021_CMD_SET_DIO_RF_SWITCH_CONFIG;
        assert(lora_backend_init(&config) != 0);
        failed();
    } else {
        assert(lora_backend_init(&config) == 0);
        if(test == "tx_interval") {
            auto launches = commands(RADIOLIB_LR2021_CMD_SET_TX);
            auto before = fake::now;
            assert(lora_backend_send("paced") == 0);
            assert(fake::now == before); // The first packet starts immediately.
            assert(commands(RADIOLIB_LR2021_CMD_SET_TX) == ++launches);
            fake::now += 175; // The gap is measured after completion, not TX start.
            fake::raise_irq(RADIOLIB_LR2021_IRQ_TX_DONE);
            lora_backend_poll();
            assert(snapshot().tx_count == 1 && snapshot().state == LORA_STATE_SENDING);
            assert(fake::tx_fifo.empty());
            auto transfers = fake::spi_transfers;
            before = fake::now;
            for(int i = 0; i < 3; ++i) {
                lora_backend_wait(250); // Keep respecting UI deadlines in the gap.
                assert(fake::last_wait == 250);
            }
            fake::queue_edge(); // A late GPIO edge must not shorten the gap.
            lora_backend_poll();
            lora_backend_wait(249);
            assert(fake::now - before == 999);
            assert(fake::spi_transfers == transfers);
            assert(commands(RADIOLIB_LR2021_CMD_SET_TX) == launches);
            assert(lora_backend_apply_config(&config) == -2);
            assert(lora_backend_start_receive() == -2);
            lora_backend_wait(120000);
            assert(fake::now - before == 1000);
            assert(commands(RADIOLIB_LR2021_CMD_SET_TX) == ++launches);
            assert(fake::tx_fifo == fake::Bytes({'p','a','c','e','d','#','2'}));
            assert(snapshot().tx_count == 1 && snapshot().last_error == 0);

            fake::raise_irq(RADIOLIB_LR2021_IRQ_TX_DONE);
            lora_backend_poll();
            fake::now += 5000; // A delayed event loop sends only one next packet.
            lora_backend_poll();
            assert(commands(RADIOLIB_LR2021_CMD_SET_TX) == ++launches);
            assert(snapshot().tx_count == 2 && snapshot().last_error == 0);
            fake::raise_irq(RADIOLIB_LR2021_IRQ_TX_DONE);
            lora_backend_poll();
            assert(snapshot().tx_count == 3);
            before = fake::now;
            assert(lora_backend_cancel_send() == 0);
            assert(fake::now == before && snapshot().state == LORA_STATE_READY);
            assert(snapshot().tx_count == 3); // Cancelling the gap cannot recount TX.
            assert(lora_backend_start_receive() == 0);
            fake::now += 2000;
            lora_backend_poll();
            assert(snapshot().state == LORA_STATE_RECEIVING);
            assert(commands(RADIOLIB_LR2021_CMD_SET_TX) == launches);
            assert(lora_backend_stop_receive() == 0);

            before = fake::now;
            assert(lora_backend_send("again") == 0);
            assert(fake::now == before);
            assert(commands(RADIOLIB_LR2021_CMD_SET_TX) == ++launches);
            fake::raise_irq(RADIOLIB_LR2021_IRQ_TX_DONE);
            lora_backend_poll();
            lora_backend_deinit(); // Exiting during a gap cancels the scheduled TX.
            transfers = fake::spi_transfers;
            lora_backend_wait(2000);
            assert(fake::spi_transfers == transfers && snapshot().state == LORA_STATE_OFFLINE);
            assert(commands(RADIOLIB_LR2021_CMD_SET_TX) == launches);
            assert(lora_backend_init(&config) == 0);
            assert(lora_backend_send("fresh") == 0);
            assert(commands(RADIOLIB_LR2021_CMD_SET_TX) == ++launches);
            assert(lora_backend_cancel_send() == 0);
        } else if(test == "missed_irq") {
            // The chip completes successfully but the host never sees an edge.
            fake::suppress_irq_edges = true;
            assert(lora_backend_start_receive() == 0);
            auto callbacks = fake::interrupt_callbacks;
            auto transfers = fake::spi_transfers;
            for(unsigned i = 0; i < 200; ++i) lora_backend_poll();
            assert(fake::spi_transfers == transfers); // No tight-loop SPI polling.
            fake::packet = {'h','e','l','l','o'};
            fake::raise_irq(RADIOLIB_LR2021_IRQ_RX_DONE);
            auto before = fake::now;
            lora_backend_wait(120000);
            assert(snapshot().rx_count == 1 && std::strcmp(snapshot().last_rx, "hello") == 0);
            assert(fake::now - before <= 100);
            assert(fake::interrupt_callbacks == callbacks);
            assert(snapshot().state == LORA_STATE_RECEIVING);
            lora_backend_wait(1000);
            assert(snapshot().rx_count == 1); // The same completion cannot count twice.
            fake::raise_irq(RADIOLIB_LR2021_IRQ_RX_DONE | RADIOLIB_LR2021_IRQ_CRC_ERROR);
            lora_backend_wait(1000);
            assert(snapshot().rx_count == 1 && snapshot().last_error == RADIOLIB_ERR_CRC_MISMATCH);
            fake::packet = {'o','k'};
            fake::raise_irq(RADIOLIB_LR2021_IRQ_RX_DONE);
            lora_backend_wait(1000);
            assert(snapshot().rx_count == 2 && snapshot().last_error == 0);
            assert(lora_backend_stop_receive() == 0);
            transfers = fake::spi_transfers;
            lora_backend_wait(1000);
            assert(fake::spi_transfers == transfers); // Ready/offline still do no SPI reads.
            assert(lora_backend_send("no-edge") == 0);
            fake::raise_irq(RADIOLIB_LR2021_IRQ_TX_DONE);
            before = fake::now;
            lora_backend_wait(120000);
            assert(snapshot().tx_count == 1 && fake::now - before <= 100);
            assert(snapshot().state == LORA_STATE_SENDING);
            // No chip completion must still time out; polling isn't a TX acknowledgement.
            for(unsigned i = 0; i < 100 && snapshot().state == LORA_STATE_SENDING; ++i)
                lora_backend_wait(120000);
            assert(snapshot().last_error == RADIOLIB_ERR_TX_TIMEOUT && snapshot().tx_count == 1);
            assert(lora_backend_start_receive() == 0);
            fake::raise_irq(RADIOLIB_LR2021_IRQ_CMD_ERROR);
            lora_backend_wait(1000);
            failed();
            assert(fake::interrupt_callbacks == callbacks);
            fake::suppress_irq_edges = false;
        } else if(test == "reconfigure") {
            assert(commands(RADIOLIB_LR2021_CMD_CALIB_FRONT_END) == 1);
            assert(lora_backend_apply_config(&config) == 0);
            assert(commands(RADIOLIB_LR2021_CMD_CALIB_FRONT_END) == 2);
        } else if(test == "tx_completion_race") {
            assert(lora_backend_send("cancel") == 0);
            fake::complete_tx_on_standby = true;
            assert(lora_backend_cancel_send() == 0);
            assert(snapshot().tx_count == 1 && snapshot().state == LORA_STATE_READY);
            lora_backend_poll();
            assert(snapshot().tx_count == 1); // The queued edge must not double count.
            assert(lora_backend_send("deadline") == 0);
            fake::complete_tx_on_standby = true;
            for(unsigned i = 0; i < 100 && snapshot().tx_count < 2; ++i) lora_backend_wait(120000);
            assert(snapshot().tx_count == 2 && snapshot().state == LORA_STATE_SENDING);
            assert(snapshot().last_error == 0); // Completion wins over the watchdog.
            assert(lora_backend_cancel_send() == 0);
            assert(snapshot().tx_count == 2);
        } else if(test == "cancel_tx" || test == "tx_cleanup_error") {
            assert(lora_backend_send("old") == 0);
            assert(!fake::tx_fifo.empty()); // Cancel before the FIFO has drained.
            if(test == "tx_cleanup_error") {
                fake::reject_command = RADIOLIB_LR2021_CMD_CLEAR_IRQ;
                assert(lora_backend_cancel_send() != 0);
                failed();
            } else {
                assert(lora_backend_cancel_send() == 0);
                assert(fake::tx_fifo.empty());
                assert(lora_backend_send("new") == 0);
                assert(fake::tx_fifo == fake::Bytes({'n','e','w','#','2'}));
                assert(lora_backend_cancel_send() == 0);
            }
        } else {
            assert(lora_backend_start_receive() == 0);
            fake::packet = {'o','l','d'};
            if(test == "status_error") {
                fake::reject_status = true;
                fake::queue_edge();
                lora_backend_wait(250);
                failed();
            } else if(test == "stats_error") {
                fake::reject_command = RADIOLIB_LR2021_CMD_GET_LORA_PACKET_STATUS;
                fake::raise_irq(RADIOLIB_LR2021_IRQ_RX_DONE);
                lora_backend_wait(250);
                assert(snapshot().rx_count == 0);
                failed();
            } else {
                assert(test == "bad_rx" || test == "rx_cleanup_error");
                if(test == "rx_cleanup_error") fake::reject_command = RADIOLIB_LR2021_CMD_CLEAR_RX_FIFO;
                fake::raise_irq(RADIOLIB_LR2021_IRQ_RX_DONE | RADIOLIB_LR2021_IRQ_CRC_ERROR);
                lora_backend_wait(250);
                if(test == "rx_cleanup_error") failed();
                else {
                    assert(fake::rx_fifo.empty());
                    fake::packet = {'g','o','o','d'};
                    fake::raise_irq(RADIOLIB_LR2021_IRQ_RX_DONE);
                    lora_backend_wait(250);
                    assert(snapshot().rx_count == 1 && std::strcmp(snapshot().last_rx, "good") == 0);
                    assert(!fake::packet_read_while_receiving);
                    assert(lora_backend_stop_receive() == 0);
                }
            }
        }
    }
    fake::reject_command = 0; fake::reject_status = false;
    assert(lora_backend_apply_config(&config) == 0); // Every failure remains recoverable.
    lora_backend_deinit();
    std::printf("Review regression passed: %s\n", test.c_str());
}
