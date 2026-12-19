#pragma once

#include <Arduino.h>

#if defined(ARDUINO_GENERIC_F103C8TX) && !defined(C8_ARDUINO_ADC)
#include <stm32f1xx_ll_adc.h>

namespace BootSeed {
// Only one reading is used, before any other peripheral owns ADC1.
// Keep the same PA0 input, calibration, 13.5-cycle sampling and 10-bit
// conversion as STM32duino analogRead(0), without the multi-ADC dispatcher.
inline bool waitForCalibration(uint32_t mask) {
    const uint32_t start = millis();
    while (ADC1->CR2 & mask)
        if (millis() - start > 10) return false;
    return true;
}

inline uint32_t sample() {
    LL_ADC_REG_SetTriggerSource(ADC1, LL_ADC_REG_TRIG_SOFTWARE);
    LL_ADC_REG_SetSequencerRanks(ADC1, LL_ADC_REG_RANK_1, LL_ADC_CHANNEL_0);
    LL_ADC_SetChannelSamplingTime(ADC1, LL_ADC_CHANNEL_0, LL_ADC_SAMPLINGTIME_13CYCLES_5);
    LL_ADC_Enable(ADC1);
    delayMicroseconds(2);
    SET_BIT(ADC1->CR2, ADC_CR2_RSTCAL);
    if (!waitForCalibration(ADC_CR2_RSTCAL)) return 0;
    LL_ADC_StartCalibration(ADC1);
    if (!waitForCalibration(ADC_CR2_CAL)) return 0;
    LL_ADC_REG_StartConversionSWStart(ADC1);
    const uint32_t start = millis();
    while (!LL_ADC_IsActiveFlag_EOS(ADC1))
        if (millis() - start > 10) return 0;
    const uint32_t raw = LL_ADC_REG_ReadConversionData12(ADC1);
    return raw < 4 ? 0 : ((raw + 1) >> 2) - 1;
}

inline uint32_t read() {
    static_assert(PA0 == A0 && ADC_RESOLUTION == 10, "C8 seed input is A0 at 10 bits");
    __HAL_RCC_GPIOA_CLK_ENABLE();
    GPIO_InitTypeDef pin{};
    pin.Pin = GPIO_PIN_0;
    pin.Mode = GPIO_MODE_ANALOG;
    HAL_GPIO_Init(GPIOA, &pin);
    __HAL_RCC_ADC_CONFIG(RCC_ADCPCLK2_DIV6);
    __HAL_RCC_ADC1_CLK_ENABLE();
    const uint32_t seed = sample();
    LL_ADC_Disable(ADC1);
    __HAL_RCC_ADC1_CLK_DISABLE();
    return seed;
}
}
#else
namespace BootSeed {
inline uint32_t read() { return analogRead(0); }
}
#endif
