#include "platform/Recovery.h"
#include "platform/BoardConfig.h"
#include "platform/CalibratedST7735.h"
#include "pet/PetStorage.h"
#include <Arduino.h>

extern SdFat SD;
extern PetStorage petStorage;
extern Pet pet;
extern CalibratedST7735 tft;

namespace {
// A reset request survives SYSRESETREQ, never a power cycle.
constexpr uint32_t fault = 0x53444631, separate = 0x53444e31;
__attribute__((section(".noinit"))) volatile uint32_t request;
volatile uint16_t alive;
uint32_t chordAt;
bool shown, armed;

[[noreturn]] void restart(uint32_t reason) {
    request = reason;
    NVIC_SystemReset();
    for (;;) {}
}
}

extern "C" __attribute__((noinline,used)) void petSpiFault() { restart(fault); }

#if defined(ARDUINO_GENERIC_F103C8TX)
// WWDG stops with APB1 in STOP. SysTick bridges its short hardware window
// only while the foreground lease is live. A stalled loop cannot renew it.
extern "C" void osSystickHandler() {
    if (alive) {
        --alive;
        if ((HAL_GetTick() & 15U) == 0) WWDG->CR = 0xff;
    }
}
#endif

namespace Recovery {
void progress() {
#if defined(ARDUINO_GENERIC_F103C8TX)
    alive = 12000;
#endif
}

Request begin() {
    const uint32_t flags = RCC->CSR;
    const uint32_t reason = request;
    request = 0;
    RCC->CSR |= RCC_CSR_RMVF;
#if defined(ARDUINO_GENERIC_F103C8TX)
    RCC->APB1ENR |= RCC_APB1ENR_WWDGEN;
    WWDG->CFR = WWDG_CFR_WDGTB | 0x7f;
    WWDG->CR = 0xff;
    progress();
#endif
    // Some startup paths clear SFTRSTF before setup. A retained fault
    // marker may only inhibit writes, never authorize a new save.
    if ((flags & RCC_CSR_WWDGRSTF) || reason == fault) return Request::Safe;
    if ((flags & RCC_CSR_SFTRSTF) && reason == separate) return Request::Separate;
    return Request::Normal;
}

bool mount() {
    if (SD.begin(BoardConfig::SdCsPin, SD_SCK_MHZ(BoardConfig::SdSpiMhz))) return true;
    SD.end();
    delay(100);
    return SD.begin(BoardConfig::SdCsPin, SD_SCK_MHZ(8));
}

void service() {
    if (!shown) {
        shown = true;
        tft.setTextSize(1);
        tft.setTextColor(ST77XX_RED, ST77XX_BLACK);
        tft.setCursor(2, 100);
        tft.print("OK: retry");
        if (petStorage.hasReadOnlyPreview()) {
            tft.setCursor(2, 112);
            tft.print("Read only day ");
            tft.print(pet.stageDays());
        } else if (petStorage.canStartSeparately()) {
            tft.setCursor(2, 112);
            tft.print("L+R 3s: new save");
        }
    }
    const bool ok = !digitalRead(BoardConfig::ConfirmCommandButtonPin);
    const bool left = !digitalRead(BoardConfig::PreviousCommandButtonPin);
    const bool right = !digitalRead(BoardConfig::NextCommandButtonPin);
    if (!ok && !left && !right) armed = true;
    if (!armed) return;
    if (ok && !left && !right) restart(0);
    if (!ok && left && right && petStorage.canStartSeparately()) {
        if (!chordAt) chordAt = millis();
        if (millis() - chordAt >= 3000) restart(separate);
    } else chordAt = 0;
}
}
