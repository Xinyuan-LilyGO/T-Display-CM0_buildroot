#include "lora_backend.h"
#include "radio_hal.h"
#include "radio_device.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>

namespace {
std::mutex mutex;
struct RadioDevice {
    Module module{&radio_hal(), RADIOLIB_NC, radio_irq_pin, radio_reset_pin, radio_busy_pin};
    AppRadio radio{&module};
};
std::optional<RadioDevice> device{std::in_place};
AppRadio & radio() { return device->radio; }
lora_snapshot_t state{LORA_STATE_OFFLINE, false, 0, 0, 0, 0, 0, "", "", "Radio is offline"};
const lora_config_t defaults{915.0f, 500.0f, 7, 7, 2};
char tx_base[52] = {}, pending_tx[64] = {};
uint32_t sequence = 0;
RadioLibTime_t tx_started = 0, tx_timeout = 0;
constexpr RadioLibTime_t tx_packet_gap = 1000;
RadioLibTime_t tx_gap_started = 0;
bool tx_waiting = false;
// An asserted/missed GPIO edge must not leave a completed RX unread forever.
// Read status (without clearing it) at a bounded rate while RX/TX is active.
constexpr RadioLibTime_t irq_check_interval = 100;
RadioLibTime_t irq_checked_at = 0;
bool warned_tx_irq = false, warned_rx_irq = false;
// Dispatched by the Linux event loop on the backend thread, never from an ISR.
bool irq_pending = false;
void on_radio_irq() { irq_pending = true; }
constexpr uint32_t radio_errors = RADIOLIB_LR2021_IRQ_ERROR | RADIOLIB_LR2021_IRQ_CMD_ERROR;
constexpr uint32_t tx_events = RADIOLIB_LR2021_IRQ_TX_DONE | RADIOLIB_LR2021_IRQ_TIMEOUT | radio_errors;
constexpr uint32_t rx_events = RADIOLIB_LR2021_IRQ_RX_DONE | RADIOLIB_LR2021_IRQ_TIMEOUT | radio_errors |
    RADIOLIB_LR2021_IRQ_CRC_ERROR | RADIOLIB_LR2021_IRQ_LORA_HDR_CRC_ERROR | RADIOLIB_LR2021_IRQ_LEN_ERROR;

void discard_irq_events() {
    radio_hal_wait_interrupt(0);
    irq_pending = false;
}

bool busy() { return state.state == LORA_STATE_SENDING || state.state == LORA_STATE_RECEIVING; }
int checked(int result) { return radio_hal_error() ? radio_hal_error() : result; }

int finish_tx(uint32_t & final_irq) {
    // Stop first so a completion racing with cancellation/watchdog is counted.
    int result = checked(radio().standby());
    if(!result) result = checked(radio().read_irq(final_irq));
    if(!result) result = checked(radio().clearIrqFlags(RADIOLIB_LR2021_IRQ_ALL));
    if(!result) result = checked(radio().clearTxBuffer());
    return result;
}

int finish_rx() {
    int result = checked(radio().standby());
    if(!result) result = checked(radio().clear_rx_buffer());
    if(!result) result = checked(radio().clearIrqFlags(RADIOLIB_LR2021_IRQ_ALL));
    return result;
}

const char * error_text(int error) {
    switch(error) {
        case RADIOLIB_ERR_CHIP_NOT_FOUND: return "LR2021 not found; check SPI/reset/power";
        case RADIOLIB_ERR_INVALID_FREQUENCY: return "invalid frequency";
        case RADIOLIB_ERR_INVALID_BANDWIDTH: return "invalid bandwidth";
        case RADIOLIB_ERR_INVALID_SPREADING_FACTOR: return "invalid spreading factor";
        case RADIOLIB_ERR_INVALID_CODING_RATE: return "invalid coding rate";
        case RADIOLIB_ERR_INVALID_OUTPUT_POWER: return "invalid output power";
        case RADIOLIB_ERR_PACKET_TOO_LONG: return "packet is too long";
        case RADIOLIB_ERR_NULL_POINTER: return "missing input";
        case RADIOLIB_ERR_TX_TIMEOUT: return "transmit completion timed out";
        case RADIOLIB_ERR_CRC_MISMATCH: return "packet CRC mismatch";
        case RADIOLIB_ERR_LORA_HEADER_DAMAGED: return "LoRa packet header damaged";
        case RADIOLIB_ERR_SPI_CMD_TIMEOUT: return "SPI command timed out; check BUSY";
        case RADIOLIB_ERR_SPI_CMD_INVALID: return "invalid SPI command";
        case RADIOLIB_ERR_SPI_CMD_FAILED: return "radio command failed";
        default: return "RadioLib operation failed";
    }
}

int fail(int result, const char * context, bool release = true) {
    tx_waiting = false;
    const char * detail = radio_hal_error() ? radio_hal_error_message() : error_text(result);
    state.last_error = result;
    state.state = LORA_STATE_ERROR;
    std::snprintf(state.message, sizeof(state.message), "%s: %s", context, detail);
    pending_tx[0] = tx_base[0] = '\0';
    if(release) {
        radio().clearIrqAction();
        radio_hal().term();
        state.configured = false;
    }
    irq_pending = false;
    return result;
}

void ready(const char * message) {
    tx_waiting = false;
    state.state = LORA_STATE_READY;
    state.configured = true;
    state.last_error = 0;
    std::snprintf(state.message, sizeof(state.message), "%s", message);
}

int validate(const lora_config_t & config) {
    float f = config.frequency_mhz;
    bool low = f >= 150 && f <= 1090;
    if(!std::isfinite(f) || !(low || (f >= 1900 && f <= 2200) || (f >= 2400 && f <= 2500)))
        return RADIOLIB_ERR_INVALID_FREQUENCY;
    if(config.bandwidth_khz != 62.5f && config.bandwidth_khz != 125 &&
       config.bandwidth_khz != 250 && config.bandwidth_khz != 500)
        return RADIOLIB_ERR_INVALID_BANDWIDTH;
    if(config.spreading_factor < 5 || config.spreading_factor > 12)
        return RADIOLIB_ERR_INVALID_SPREADING_FACTOR;
    if(config.coding_rate < 5 || config.coding_rate > 8)
        return RADIOLIB_ERR_INVALID_CODING_RATE;
    if(config.power_dbm < (low ? -9 : -19) || config.power_dbm > (low ? 22 : 12))
        return RADIOLIB_ERR_INVALID_OUTPUT_POWER;
    return 0;
}

int configure(const lora_config_t & config) {
    int result = validate(config);
    if(result) return fail(result, "Config rejected", false);
    // A power cycle invalidates the driver's cached calibration and frequency,
    // even if the new profile uses the same band/frequency.
    radio().clearIrqAction();
    radio_hal().term();
    device.emplace();
    irq_pending = false;
    warned_tx_irq = warned_rx_irq = false;
    state.configured = false;
    ConfigLoRa_t settings;
    settings.frequency = static_cast<uint32_t>(std::llround(double(config.frequency_mhz) * 1000000));
    settings.bandwidth = static_cast<uint32_t>(std::llround(double(config.bandwidth_khz) * 1000));
    settings.spreadingFactor = config.spreading_factor;
    settings.codingRate = config.coding_rate;
    settings.syncWord = 0x12;
    settings.power = config.power_dbm;
    settings.preambleLength = 8;
    radio().tcxoVoltage = RadioLibTCXOVoltage_t::Voltage3V0;
    // Board wiring confirmed: LR2021 DIO11 feeds host GPIO25.
    // The chip DIO number is independent of the Linux GPIO line number.
    radio().irqDioNum = 11;
    // Match the original 16E8 board:
    // DIO7 selects HF TX, DIO6 selects HF RX; both are low for sub-GHz/standby.
    result = checked(radio().begin(settings));
    if(!result) result = checked(radio().configure_rf_switch(7, 1U << (LR2021::MODE_TX_HF - 1)));
    if(!result) result = checked(radio().configure_rf_switch(6, 1U << (LR2021::MODE_RX_HF - 1)));
    if(!result) result = checked(radio().explicitHeader());
    if(!result) result = checked(radio().clearIrqFlags(RADIOLIB_LR2021_IRQ_ALL));
    if(!result) {
        radio().setIrqAction(on_radio_irq);
        result = checked(0);
    }
    if(result) return fail(result, "Radio init failed");
    ready("LR2021 ready");
    return 0;
}

int next_packet() {
    tx_waiting = false;
    discard_irq_events();
    std::snprintf(pending_tx, sizeof(pending_tx), "%s#%lu", tx_base, (unsigned long)++sequence);
    size_t length = std::strlen(pending_tx);
    auto airtime = radio().lora_airtime(length);
    RadioModeConfig_t mode{};
    mode.transmit = {reinterpret_cast<const uint8_t *>(pending_tx), length, 0};
    int result = checked(0);
    if(!result) result = checked(radio().clearTxBuffer());
    if(!result) result = checked(radio().stageMode(RADIOLIB_RADIO_MODE_TX, &mode));
    if(!result) result = checked(radio().setIrqFlags(tx_events));
    if(!result) result = checked(radio().launchMode());
    if(result) return fail(result, "Send failed");
    tx_timeout = static_cast<RadioLibTime_t>(std::max<uint64_t>(1000, (uint64_t(airtime) * 2 + 999) / 1000 + 500));
    tx_started = radio_hal().millis();
    irq_checked_at = tx_started;
    state.state = LORA_STATE_SENDING;
    state.last_error = 0;
    std::snprintf(state.message, sizeof(state.message), "Sending...");
    return 0;
}

void record_sent() {
    ++state.tx_count;
    std::snprintf(state.last_tx, sizeof(state.last_tx), "%s", pending_tx);
    pending_tx[0] = '\0';
}

int listen() {
    discard_irq_events();
    RadioModeConfig_t mode{};
    // Receive one packet then rearm after reading it. This preserves its FIFO
    // and metrics even if the Linux event loop is delayed by a display update.
    mode.receive = {RADIOLIB_LR2021_RX_TIMEOUT_NONE, 0, RADIOLIB_IRQ_RX_DEFAULT_FLAGS,
                    RADIOLIB_IRQ_RX_DEFAULT_MASK, 0};
    int result = checked(0);
    if(!result) result = checked(radio().clear_rx_buffer());
    if(!result) result = checked(radio().stageMode(RADIOLIB_RADIO_MODE_RX, &mode));
    // Route every terminal event before starting the receiver.
    if(!result) result = checked(radio().setIrqFlags(rx_events));
    if(!result) result = checked(radio().launchMode());
    if(result) return fail(result, "Receive start failed");
    irq_checked_at = radio_hal().millis();
    state.state = LORA_STATE_RECEIVING;
    state.last_error = 0;
    std::snprintf(state.message, sizeof(state.message), "Listening...");
    return 0;
}
}

int lora_backend_init(const lora_config_t * config) {
    std::lock_guard<std::mutex> lock(mutex);
    if(busy()) return -2;
    return configure(config ? *config : defaults);
}

void lora_backend_deinit(void) {
    std::lock_guard<std::mutex> lock(mutex);
    if(state.configured && !radio_hal_error()) (void)radio().standby();
    radio().clearIrqAction();
    radio_hal().term();
    irq_pending = false;
    state.state = LORA_STATE_OFFLINE;
    tx_waiting = false;
    state.configured = false;
    state.last_error = 0;
    pending_tx[0] = tx_base[0] = '\0';
    std::snprintf(state.message, sizeof(state.message), "Radio is offline");
}

int lora_backend_apply_config(const lora_config_t * config) {
    std::lock_guard<std::mutex> lock(mutex);
    if(busy()) return -2;
    if(!config) return fail(RADIOLIB_ERR_NULL_POINTER, "Config rejected", false);
    int result = configure(*config);
    if(!result) ready("Config applied");
    return result;
}

int lora_backend_send(const char * payload) {
    std::lock_guard<std::mutex> lock(mutex);
    if(!state.configured || busy()) return -2;
    if(!payload || !payload[0]) return fail(RADIOLIB_ERR_NULL_POINTER, "Send rejected", false);
    if(std::strlen(payload) >= sizeof(tx_base)) return fail(RADIOLIB_ERR_PACKET_TOO_LONG, "Send rejected", false);
    std::snprintf(tx_base, sizeof(tx_base), "%s", payload);
    return next_packet();
}

int lora_backend_cancel_send(void) {
    std::lock_guard<std::mutex> lock(mutex);
    if(state.state != LORA_STATE_SENDING) return -2;
    // During the gap the completed packet was already counted and cleaned up.
    if(!tx_waiting) {
        uint32_t irq = 0;
        int result = finish_tx(irq);
        if(result) return fail(result, "Cancel send failed");
        if(irq & radio_errors) return fail(RADIOLIB_ERR_SPI_CMD_FAILED, "Radio hardware error");
        if(irq & RADIOLIB_LR2021_IRQ_TX_DONE) record_sent();
    }
    discard_irq_events();
    if(checked(0)) return fail(checked(0), "IRQ cleanup failed");
    pending_tx[0] = tx_base[0] = '\0';
    ready("Send cancelled");
    return 0;
}

int lora_backend_start_receive(void) {
    std::lock_guard<std::mutex> lock(mutex);
    if(!state.configured || busy()) return -2;
    return listen();
}

int lora_backend_stop_receive(void) {
    std::lock_guard<std::mutex> lock(mutex);
    if(state.state != LORA_STATE_RECEIVING) return -2;
    int result = finish_rx();
    if(result) return fail(result, "Cancel receive failed");
    discard_irq_events();
    if(checked(0)) return fail(checked(0), "IRQ cleanup failed");
    ready("Receive cancelled");
    return 0;
}

static void service_radio() {
    if(state.configured && radio_hal_error()) { fail(checked(0), "IRQ wait failed"); return; }
    if(!busy()) { irq_pending = false; return; }
    RadioLibTime_t now = radio_hal().millis();
    if(tx_waiting) {
        irq_pending = false;
        if(now - tx_gap_started >= tx_packet_gap) (void)next_packet();
        return;
    }
    bool expired = state.state == LORA_STATE_SENDING && now - tx_started >= tx_timeout;
    bool from_gpio = irq_pending;
    if(!from_gpio && !expired && now - irq_checked_at < irq_check_interval) return;
    irq_pending = false;
    irq_checked_at = now;
    uint32_t irq = 0;
    int result = checked(radio().read_irq(irq));
    if(result) { fail(result, "IRQ read failed"); return; }
    const bool sending = state.state == LORA_STATE_SENDING;
    bool & warned = sending ? warned_tx_irq : warned_rx_irq;
    if(!from_gpio && !warned && (irq & (sending ? tx_events : rx_events))) {
        std::fprintf(stderr, "[lora_radio] %s IRQ=0x%08lX found by SPI status check without GPIO event; processing chip status\n",
                     sending ? "TX" : "RX", static_cast<unsigned long>(irq));
        warned = true;
    }
    if(irq & (RADIOLIB_LR2021_IRQ_ERROR | RADIOLIB_LR2021_IRQ_CMD_ERROR)) {
        fail(RADIOLIB_ERR_SPI_CMD_FAILED, "Radio hardware error");
        return;
    }
    if(state.state == LORA_STATE_SENDING) {
        if((irq & tx_events) || expired) {
            result = finish_tx(irq);
            if(result) { fail(result, "Send finish failed"); return; }
            if(irq & radio_errors) fail(RADIOLIB_ERR_SPI_CMD_FAILED, "Radio hardware error");
            else if(irq & RADIOLIB_LR2021_IRQ_TX_DONE) {
                record_sent();
                // Stay cancellable as SENDING, with the radio in standby.
                // Use an event-loop deadline so the UI keeps responding.
                tx_waiting = true;
                tx_gap_started = radio_hal().millis();
                std::snprintf(state.message, sizeof(state.message), "Next packet in 1 s...");
            } else fail(RADIOLIB_ERR_TX_TIMEOUT, "Send timeout", false);
        }
        return;
    }

    if(!(irq & rx_events)) return;
    // Freeze the packet and refresh flags before inspecting its length/metrics.
    result = checked(radio().standby());
    if(!result) result = checked(radio().read_irq(irq));
    if(result) { fail(result, "Receive stop failed"); return; }
    if(irq & radio_errors) { fail(RADIOLIB_ERR_SPI_CMD_FAILED, "Radio hardware error"); return; }
    const uint32_t bad_packet = RADIOLIB_LR2021_IRQ_CRC_ERROR |
        RADIOLIB_LR2021_IRQ_LORA_HDR_CRC_ERROR | RADIOLIB_LR2021_IRQ_LEN_ERROR;
    if(irq & bad_packet) {
        result = finish_rx();
        if(result) { fail(result, "Receive cleanup failed"); return; }
        if(listen()) return;
        state.last_error = (irq & RADIOLIB_LR2021_IRQ_LORA_HDR_CRC_ERROR) ? RADIOLIB_ERR_LORA_HEADER_DAMAGED :
            (irq & RADIOLIB_LR2021_IRQ_LEN_ERROR) ? RADIOLIB_ERR_PACKET_TOO_LONG : RADIOLIB_ERR_CRC_MISMATCH;
        std::snprintf(state.message, sizeof(state.message), "Receive: %s", error_text(state.last_error));
    } else if(irq & RADIOLIB_LR2021_IRQ_RX_DONE) {
        // Always drain the entire radio FIFO, then shorten only the UI preview.
        uint8_t packet[RADIOLIB_LR2021_MAX_PACKET_LENGTH] = {};
        uint8_t length = 0;
        float rssi = 0, snr = 0;
        result = checked(radio().getLoRaPacketStatus(nullptr, nullptr, &length, &snr, &rssi));
        if(!result && length) result = checked(radio().readRadioRxFifo(packet, length));
        if(result) { fail(result, "Read failed"); return; }
        result = finish_rx();
        if(result) { fail(result, "Receive finish failed"); return; }
        size_t count = std::min(size_t(length), sizeof(state.last_rx) - 1);
        for(size_t i = 0; i < count; ++i)
            state.last_rx[i] = packet[i] >= 32 && packet[i] < 127 ? static_cast<char>(packet[i]) : '.';
        state.last_rx[count] = '\0';
        if(!length) std::snprintf(state.last_rx, sizeof(state.last_rx), "<empty packet>");
        state.rssi_dbm = rssi;
        state.snr_db = snr;
        ++state.rx_count;
        if(!listen()) std::snprintf(state.message, sizeof(state.message), "Packet received, listening...");
    } else if(irq & RADIOLIB_LR2021_IRQ_TIMEOUT) {
        result = finish_rx();
        if(result) fail(result, "Receive stop failed");
        else listen();
    }
}

void lora_backend_poll(void) {
    std::lock_guard<std::mutex> lock(mutex);
    radio_hal_wait_interrupt(0);
    service_radio();
}

void lora_backend_wait(uint32_t timeout_ms) {
    std::lock_guard<std::mutex> lock(mutex);
    if(tx_waiting) {
        RadioLibTime_t elapsed = radio_hal().millis() - tx_gap_started;
        uint32_t remaining = elapsed >= tx_packet_gap ? 0 : static_cast<uint32_t>(tx_packet_gap - elapsed);
        timeout_ms = std::min(timeout_ms, remaining);
    } else if(busy()) {
        RadioLibTime_t elapsed = radio_hal().millis() - irq_checked_at;
        uint32_t remaining = elapsed >= irq_check_interval ? 0 : static_cast<uint32_t>(irq_check_interval - elapsed);
        timeout_ms = std::min(timeout_ms, remaining);
    }
    if(state.state == LORA_STATE_SENDING && !tx_waiting) {
        RadioLibTime_t elapsed = radio_hal().millis() - tx_started;
        uint32_t remaining = elapsed >= tx_timeout ? 0 : static_cast<uint32_t>(tx_timeout - elapsed);
        timeout_ms = std::min(timeout_ms, remaining);
    }
    radio_hal_wait_interrupt(irq_pending ? 0 : timeout_ms);
    service_radio();
}

void lora_backend_get_snapshot(lora_snapshot_t * snapshot) {
    if(!snapshot) return;
    std::lock_guard<std::mutex> lock(mutex);
    *snapshot = state;
}
