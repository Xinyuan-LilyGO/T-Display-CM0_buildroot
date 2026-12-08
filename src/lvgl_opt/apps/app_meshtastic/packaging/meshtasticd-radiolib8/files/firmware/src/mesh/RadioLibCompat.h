#pragma once

#include <RadioLib.h>
#include <cmath>

#if defined(MESHTASTIC_RADIOLIB8_LR2021) &&                                                                                      \
    (RADIOLIB_VERSION_MAJOR != 8 || RADIOLIB_VERSION_MINOR != 0 || RADIOLIB_VERSION_PATCH != 0)
#error "buildroot-radiolib8 requires the pinned RadioLib 8.0.0 source"
#endif

#if RADIOLIB_VERSION_MAJOR >= 8
#if !defined(MESHTASTIC_RADIOLIB8_LR2021) || !defined(ARCH_PORTDUINO)
#error "RadioLib 8 adaptation is currently limited to the buildroot-radiolib8 LR2021 target"
#endif

inline uint32_t radioLibFrequency(float mhz)
{
    return static_cast<uint32_t>(std::llround(static_cast<double>(mhz) * 1000000.0));
}

inline uint32_t radioLibBandwidth(float khz)
{
    return static_cast<uint32_t>(std::llround(static_cast<double>(khz) * 1000.0));
}

inline bool radioLibTcxoVoltage(float volts, RadioLibTCXOVoltage_t &voltage)
{
    if (!std::isfinite(volts) || volts < 0 || volts > 3.3f)
        return false;
    const int millivolts = static_cast<int>(std::lround(volts * 1000));
    switch (millivolts) {
    case 0:
        voltage = VoltageNone;
        break;
    case 1600:
        voltage = Voltage1V6;
        break;
    case 1700:
        voltage = Voltage1V7;
        break;
    case 1800:
        voltage = Voltage1V8;
        break;
    case 2200:
        voltage = Voltage2V2;
        break;
    case 2400:
        voltage = Voltage2V4;
        break;
    case 2700:
        voltage = Voltage2V7;
        break;
    case 3000:
        voltage = Voltage3V0;
        break;
    case 3300:
        voltage = Voltage3V3;
        break;
    default:
        return false;
    }
    return true;
}
#else
inline float radioLibFrequency(float mhz)
{
    return mhz;
}
inline float radioLibBandwidth(float khz)
{
    return khz;
}
#endif

template <typename R>
int16_t radioLibBeginLoRa(R &radio, float mhz, float khz, uint8_t sf, uint8_t cr, uint8_t syncWord, int8_t power,
                          uint16_t preambleLength, float tcxoVolts)
{
#if RADIOLIB_VERSION_MAJOR >= 8
    RadioLibTCXOVoltage_t voltage;
    if (!radioLibTcxoVoltage(tcxoVolts, voltage))
        return RADIOLIB_ERR_INVALID_TCXO_VOLTAGE;
    radio.tcxoVoltage = voltage;
    const ConfigLoRa_t cfg = {.frequency = radioLibFrequency(mhz),
                              .bandwidth = radioLibBandwidth(khz),
                              .spreadingFactor = sf,
                              .codingRate = cr,
                              .syncWord = syncWord,
                              .power = power,
                              .preambleLength = preambleLength};
    return radio.begin(cfg);
#else
    return radio.begin(mhz, khz, sf, cr, syncWord, power, preambleLength, tcxoVolts);
#endif
}
