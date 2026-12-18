#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#include <Arduino.h>
#include <Adafruit_ST7735.h>

namespace BoardConfig
{
constexpr int SdCsPin = PB0;

constexpr int TftCsPin = PB12;
constexpr int TftDcPin = PA8;
constexpr int TftRstPin = PB14;
constexpr int TftBacklightPin = PA9;
constexpr uint32_t TftSpiHz = 18000000;

#if defined(C8_BUTTON_PREVIOUS)
constexpr int PreviousCommandButtonPin = C8_BUTTON_PREVIOUS;
constexpr int ConfirmCommandButtonPin = C8_BUTTON_CONFIRM;
constexpr int NextCommandButtonPin = C8_BUTTON_NEXT;
#else
constexpr int NextCommandButtonPin = PA12;
constexpr int PreviousCommandButtonPin = PA10;
constexpr int ConfirmCommandButtonPin = PA11;
#endif

constexpr int AudioPwmPin = PA2;
constexpr int AudioAmpEnablePin = PA4;
constexpr int buzzerPin = AudioAmpEnablePin;

constexpr uint32_t SdSpiMhz = 21;
constexpr uint8_t TftInitTab = INITR_BLACKTAB;
constexpr int8_t TftColOffset = 2;
constexpr int8_t TftRowOffset = 1;

} // namespace BoardConfig

#endif
