#pragma once

#include "Hal.h"

/* Physical board wiring, matching app_lora's CM0Hal. NSS is driven by spidev. */
constexpr uint32_t radio_reset_pin = 7;
constexpr uint32_t radio_busy_pin = 24;
/* Logical HAL pin; its gpiochip/line are board settings, not a BCM pin number. */
constexpr uint32_t radio_irq_pin = 0x100;

/* Only the backend calls these, under its mutex. Tests supply a simulated bus. */
RadioLibHal & radio_hal();
int radio_hal_error();
const char * radio_hal_error_message();
/* Wait for GPIO edges, then dispatch RadioLib's callback on the calling thread.
 * A zero timeout drains already queued edges without sleeping. No SPI here. */
void radio_hal_wait_interrupt(uint32_t timeout_ms);
