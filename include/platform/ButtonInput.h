#pragma once

#include <Arduino.h>
#include "common/AppProfile.h"

typedef void (*ButtonCallback)();

enum class CheatButtonEvent : uint8_t { None, Entered, Exited, RestartTft, ResetPet, SetStageDays, };

class ButtonInput {
public:
#if defined(HAL_EXTI_MODULE_DISABLED)
    explicit ButtonInput(unsigned long cooldownMs = 250) : cooldownMs(cooldownMs) {}
#else
    ButtonInput(int previousPin, int nextPin, int confirmPin, unsigned long cooldownMs = 250);
#endif
    void begin();
#if ENABLE_INSTRUCTION_RESPONSE
    bool instructionSample(uint8_t &held, uint8_t &pressed, uint32_t &timestamp);
    bool instructionPending() const { return instructionConfirmPending || instructionObserved != instructionStable; }
    uint32_t instructionPendingAt() const;
    uint8_t instructionRawMask() const { return instructionObserved; }
#endif
    void clearFlags();
    void sampleDuringWork() { sampled |= readMask(); }
    // Ignore the key held across reset and ambiguous sampled chords.
    bool mountRetryPending() const { return !waitForRelease && sampled == 4; }
    bool pendingPress() const { return sampled != 0; }
    bool takeDeathPress();
    uint8_t recoveryKeys() const { return readMask(); }
    bool isHeld() const { return readMask() != 0; }
    bool isDebouncedHeld() const { return stableMask != 0; }
    bool confirmHoldPending() const { return confirmPending; }
    uint32_t wakeGeneration() const;
    CheatButtonEvent update(ButtonCallback onPrevious, ButtonCallback onNext,
                            ButtonCallback onConfirm, ButtonCallback onAnyPress,
                            ButtonCallback onConfirmHold = nullptr, bool allowShortPress = true);

private:
    uint8_t readMask() const;
    CheatButtonEvent handleStableInput(unsigned long now, ButtonCallback singleKey, ButtonCallback onAnyPress);

#if ENABLE_INSTRUCTION_RESPONSE
    uint8_t oldestPendingKey(uint32_t now) const;
    uint8_t instructionObserved = 255, instructionStable = 7;
    uint32_t instructionChangedAt[3] = {};
    uint32_t instructionConfirmAt = 0;
    bool instructionConfirmPending = false;
#endif
#if !defined(HAL_EXTI_MODULE_DISABLED)
    int previousPin;
    int nextPin;
    int confirmPin;
#endif
    unsigned long cooldownMs;
    unsigned long lastShortPressAt = 0;
    unsigned long holdStartedAt = 0;
    unsigned long gestureStartedAt = 0;
    unsigned long modeActivityAt = 0;
    volatile uint8_t sampled = 0;
    uint8_t stableMask = 0;
    uint8_t gestureMask = 0;
    bool waitForRelease = false;
    bool cheatMode = false;
    bool confirmPending = false;
    bool confirmShortAllowed = false;
    bool gestureAllowsShortPress = true;
};
