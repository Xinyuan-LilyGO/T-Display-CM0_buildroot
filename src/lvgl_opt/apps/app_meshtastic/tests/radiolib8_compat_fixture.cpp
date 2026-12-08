// The Meshtastic configuration stays in MHz/kHz; only RadioLib's boundary uses Hz.
// Pin TCXO selection before begin(), preserve packet parameters, and reject an invalid
// voltage before any hardware operation. A successful compile alone cannot catch units.
#include "RadioLibCompat.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <limits>

struct RecordingRadio {
    RadioLibTCXOVoltage_t tcxoVoltage = VoltageNone;
    ConfigLoRa_t config;
    int calls = 0;
    int16_t result = RADIOLIB_ERR_NONE;
    int16_t begin(const ConfigLoRa_t &value)
    {
        ++calls;
        config = value;
        return result;
    }
};

int main()
{
    RecordingRadio radio;
    assert(radioLibBeginLoRa(radio, 906.875f, 250.0f, 11, 5, 0x2b, 19, 16, 3.0f) == 0);
    assert(radio.config.frequency == 906875000 && radio.config.bandwidth == 250000);
    assert(radio.config.spreadingFactor == 11 && radio.config.codingRate == 5);
    assert(radio.config.syncWord == 0x2b && radio.config.power == 19 && radio.config.preambleLength == 16);
    assert(radio.tcxoVoltage == Voltage3V0);
    assert(radioLibFrequency(2425.0f) == 2425000000u);
    assert(radioLibBandwidth(62.5f) == 62500 && radioLibBandwidth(31.25f) == 31250);
    for (float voltage : {-1.0f, 1.9f, 3.4f, std::numeric_limits<float>::quiet_NaN()}) {
        assert(radioLibBeginLoRa(radio, 915, 125, 7, 5, 0x2b, 2, 16, voltage) == RADIOLIB_ERR_INVALID_TCXO_VOLTAGE);
        assert(radio.calls == 1);
    }
    RadioLibTCXOVoltage_t converted;
    assert(radioLibTcxoVoltage(0, converted) && converted == VoltageNone);
    assert(radioLibTcxoVoltage(1.6f, converted) && converted == Voltage1V6);
    assert(radioLibTcxoVoltage(3.3f, converted) && converted == Voltage3V3);
    radio.result = RADIOLIB_ERR_SPI_CMD_FAILED;
    assert(radioLibBeginLoRa(radio, 433.125f, 125.0f, 9, 7, 0x2b, 10, 32, 0) == RADIOLIB_ERR_SPI_CMD_FAILED);
    assert(radio.tcxoVoltage == VoltageNone && radio.config.frequency == 433125000);
    puts("RadioLib 8 boundary: units, TCXO, config fidelity and failure propagation PASS");
}
