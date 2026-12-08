#pragma once
#include "radio_hal.h"
#include <vector>

namespace fake {
extern bool complete_tx_on_standby;
extern uint32_t tx_launch_mask, rx_launch_mask;
using Bytes = std::vector<uint8_t>;
extern std::vector<Bytes> commands;
extern Bytes packet;
extern Bytes tx_fifo, rx_fifo;
extern uint16_t reject_command;
extern bool reject_status, packet_read_while_receiving;
extern uint32_t irq;
extern bool fail_init, fail_spi, powered;
extern bool fail_irq_attach, fail_irq_wait, interrupt_attached;
extern bool suppress_irq_edges;
extern RadioLibTime_t now;
extern size_t drained, spi_transfers, interrupt_callbacks;
extern uint32_t last_wait, irq_mask;
void raise_irq(uint32_t flags);
void queue_edge();
const Bytes & last(uint16_t opcode);
}
