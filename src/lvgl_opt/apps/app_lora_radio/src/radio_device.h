#pragma once

#include "modules/LR2021/LR2021.h"

// Keep RadioLib unmodified. These narrow wrappers preserve command status where
// its convenience getters/setters discard it, using the upstream wire format.
class AppRadio final : public LR2021 {
public:
    explicit AppRadio(Module * module) : LR2021(module) {}

    int16_t read_irq(uint32_t & flags) {
        uint8_t status = 0;
        int16_t result = getStatus(&status, nullptr, &flags);
        return result ? result : SPIparseStatus(status);
    }

    RadioLibTime_t lora_airtime(size_t length) {
        return getToA(length, ModemType_t::RADIOLIB_MODEM_LORA);
    }

    int16_t clear_rx_buffer() {
        return SPIcommand(RADIOLIB_LR2021_CMD_CLEAR_RX_FIFO, true, nullptr, 0);
    }

    int16_t configure_rf_switch(uint8_t dio, uint8_t modes) {
        uint8_t function[] = {dio, RADIOLIB_LR2021_DIO_FUNCTION_RF_SWITCH | RADIOLIB_LR2021_DIO_SLEEP_PULL_AUTO};
        int16_t result = SPIcommand(RADIOLIB_LR2021_CMD_SET_DIO_FUNCTION, true, function, sizeof(function));
        if(result) return result;
        uint8_t config[] = {dio, modes};
        return SPIcommand(RADIOLIB_LR2021_CMD_SET_DIO_RF_SWITCH_CONFIG, true, config, sizeof(config));
    }
};
