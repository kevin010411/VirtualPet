#include "platform/Recovery.h"
#include "platform/BoardConfig.h"
#include "platform/ButtonInput.h"
#include "platform/CalibratedST7735.h"
#include "pet/PetStorage.h"
#include <Arduino.h>

extern ButtonInput buttons;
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
bool armed;
uint8_t diagnostic;

[[noreturn]] void restart(uint32_t reason) {
    request = reason;
    NVIC_SystemReset();
    for (;;) {}
}
}

extern "C" __attribute__((noinline,used)) void petSpiFault() { restart(fault); }

#if defined(ARDUINO_GENERIC_F103C8TX) || defined(PLATFORM_MCU_GD32F103CBT6)
// WWDG stops with APB1 in STOP. SysTick bridges its short hardware window
// only while the foreground lease is live. A stalled loop cannot renew it.
extern "C" void osSystickHandler() {
    if (alive) {
        --alive;
        if ((HAL_GetTick() & 15U) == 0) {
            WWDG->CR = 0xff;
            buttons.sampleDuringWork();
        }
    }
}
#endif

namespace Recovery {
void progress() {
#if defined(ARDUINO_GENERIC_F103C8TX) || defined(PLATFORM_MCU_GD32F103CBT6)
    alive = 12000;
#endif
}

Request begin() {
    const uint32_t flags = RCC->CSR;
    const uint32_t reason = request;
    request = 0;
    RCC->CSR |= RCC_CSR_RMVF;
#if defined(ARDUINO_GENERIC_F103C8TX) || defined(PLATFORM_MCU_GD32F103CBT6)
    RCC->APB1ENR |= RCC_APB1ENR_WWDGEN;
    WWDG->CFR = WWDG_CFR_WDGTB | 0x7f;
    WWDG->CR = 0xff;
    progress();
#endif
    // Some startup paths clear SFTRSTF before setup. A retained fault
    // marker may only inhibit writes, never authorize a new save.
    if ((flags & RCC_CSR_WWDGRSTF) || reason == fault) {
        diagnostic = reason == fault ? 1 : 2;
        return Request::Safe;
    }
    if ((flags & RCC_CSR_SFTRSTF) && reason == separate) return Request::Separate;
    return Request::Normal;
}

bool mount() {
    if (SD.begin(BoardConfig::SdCsPin, SD_SCK_MHZ(BoardConfig::SdSpiMhz))) return true;
    SD.end();
    delay(100);
    if (SD.begin(BoardConfig::SdCsPin, SD_SCK_MHZ(8))) return true;
    // Both transactions have unwound. A successful fallback consumes the
    // startup tap without dispatching it into gameplay.
    if (buttons.mountRetryPending()) restart(0);
    return false;
}

void service(bool mounted, bool redraw) {
    if (redraw) {
        tft.setTextSize(1);
        tft.setTextColor(ST77XX_RED, ST77XX_BLACK);
        tft.setCursor(2, 100);
        tft.print("OK: retry E");
        const bool save = petStorage.hasReadOnlyPreview() || petStorage.canStartSeparately() || petStorage.full();
        tft.print(diagnostic ? diagnostic : !mounted ? 3 : save ? 4 : 5);
        if (petStorage.full()) {
            tft.setCursor(2, 88);
            tft.print("Backup A-D: full");
        }
        if (petStorage.hasReadOnlyPreview()) {
            tft.setCursor(2, 112);
            tft.print("Read only day ");
            tft.print(pet.stageDays());
        } else if (petStorage.canStartSeparately()) {
            tft.setCursor(2, 112);
            tft.print("L+R 3s: new save");
        }
    }
    // Read all three pins as one gesture, with the same wiring as gameplay.
    const uint8_t keys = buttons.recoveryKeys();
    if (!keys) armed = true;
    if (!armed) return;
    if (keys == 4) restart(0);
    if (keys == 3 && petStorage.canStartSeparately()) {
        if (!chordAt) chordAt = millis();
        if (millis() - chordAt >= 3000) restart(separate);
    } else chordAt = 0;
}
}
