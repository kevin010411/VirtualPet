#include "platform/ButtonInput.h"

namespace {
volatile uint32_t wakeCount = 0;
#if defined(HAL_EXTI_MODULE_DISABLED)
constexpr uint32_t kWakePins = C8_WAKE_A | C8_WAKE_B;
static_assert((C8_WAKE_A & C8_WAKE_B) == 0, "Each button requires its own EXTI line");
#else
void handleWakeInterrupt() { ++wakeCount; }
#endif
constexpr uint8_t kPrevious = 1;
constexpr uint8_t kNext = 2;
constexpr uint8_t kConfirm = 4;
constexpr uint8_t kAll = kPrevious | kNext | kConfirm;
constexpr unsigned long kLongPressMs = 2000;
constexpr unsigned long kModeTimeoutMs = 30000;
}

#if !defined(HAL_EXTI_MODULE_DISABLED)
ButtonInput::ButtonInput(int previousPinValue, int nextPinValue, int confirmPinValue, unsigned long cooldownMsValue)
    : previousPin(previousPinValue), nextPin(nextPinValue),
      confirmPin(confirmPinValue), cooldownMs(cooldownMsValue) {
}
#endif

void ButtonInput::begin() {
#if defined(HAL_EXTI_MODULE_DISABLED)
    if (C8_WAKE_A) __HAL_RCC_GPIOA_CLK_ENABLE();
    if (C8_WAKE_B) __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_AFIO_CLK_ENABLE();
    GPIO_InitTypeDef buttons{};
    buttons.Pin = C8_WAKE_A;
    buttons.Mode = GPIO_MODE_IT_FALLING;
    buttons.Pull = GPIO_PULLUP;
    if (C8_WAKE_A) HAL_GPIO_Init(GPIOA, &buttons);
    if (C8_WAKE_B) {
        buttons.Pin = C8_WAKE_B;
        HAL_GPIO_Init(GPIOB, &buttons);
    }
    auto enable = [](IRQn_Type irq) {
        HAL_NVIC_SetPriority(irq, 6, 0);
        HAL_NVIC_EnableIRQ(irq);
    };
    if (kWakePins & GPIO_PIN_1) enable(EXTI1_IRQn);
    if (kWakePins & 0x03e0U) enable(EXTI9_5_IRQn);
    if (kWakePins & 0xfc00U) enable(EXTI15_10_IRQn);
#else
    pinMode(previousPin, INPUT_PULLUP);
    pinMode(confirmPin, INPUT_PULLUP);
    pinMode(nextPin, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(confirmPin), handleWakeInterrupt, FALLING);
    attachInterrupt(digitalPinToInterrupt(nextPin), handleWakeInterrupt, FALLING);
    attachInterrupt(digitalPinToInterrupt(previousPin), handleWakeInterrupt, FALLING);
#endif
}

void ButtonInput::clearFlags() {
    sampled = 0;
    confirmPending = false;
#if ENABLE_INSTRUCTION_RESPONSE
    instructionObserved = 255;
    instructionStable = 7;
    instructionConfirmPending = false;
#endif
    stableMask = readMask();
    gestureMask = 0;
    holdStartedAt = 0;
    gestureStartedAt = 0;
    waitForRelease = stableMask != 0;
    cheatMode = false;
}

uint8_t ButtonInput::readMask() const {
#if defined(HAL_EXTI_MODULE_DISABLED)
    // Only read populated ports, once each. Each EXTI line has a single owner.
    uint32_t pressed = 0;
    if (C8_WAKE_A) pressed |= ~GPIOA->IDR & (C8_WAKE_B ? C8_WAKE_A : 0xffffffffU);
    if (C8_WAKE_B) pressed |= ~GPIOB->IDR & (C8_WAKE_A ? C8_WAKE_B : 0xffffffffU);
    return ((pressed & (1U << C8_PREVIOUS_LINE)) ? kPrevious : 0) |
           ((pressed & (1U << C8_NEXT_LINE)) ? kNext : 0) |
           ((pressed & (1U << C8_CONFIRM_LINE)) ? kConfirm : 0);
#else
#if defined(STM32F103xB) && defined(GPIOA)
    if (previousPin == PA10 && nextPin == PA12 && confirmPin == PA11) {
        const uint32_t pressed = ~GPIOA->IDR;
        return ((pressed >> 10) & kPrevious) | ((pressed >> 11) & kNext) |
               ((pressed >> 9) & kConfirm);
    }
#endif
    return (digitalRead(previousPin) == LOW ? kPrevious : 0) |
           (digitalRead(nextPin) == LOW ? kNext : 0) |
           (digitalRead(confirmPin) == LOW ? kConfirm : 0);
#endif
}

bool ButtonInput::takeDeathPress() {
    const uint8_t observed = readMask();
    const bool pressed = !waitForRelease && stableMask == 0 && observed != 0;
    stableMask = observed;
    cheatMode = false;
    gestureMask = 0;
    if (observed == 0) waitForRelease = false;
    if (pressed) waitForRelease = true;
    return pressed;
}

CheatButtonEvent ButtonInput::update(ButtonCallback onPrevious, ButtonCallback onNext, ButtonCallback onConfirm,
                                     ButtonCallback onAnyPress,
                                     ButtonCallback onConfirmHold,
                                     bool allowShortPress) {
    const unsigned long now = millis();
    // A complete tap may fit inside one SD read or redraw. Collapse multiple
    // samples, ignore ambiguous chords and never synthesize a long hold.
#if defined(STM32F103xB)
    const auto mask = __get_PRIMASK();
    __disable_irq();
#endif
    const uint8_t tap = sampled;
    sampled = 0;
    uint8_t observed = readMask();
#if defined(STM32F103xB)
    __set_PRIMASK(mask);
#endif
    // A sampled and released key has no outstanding hold or release edge.
    const uint8_t released = !observed && !stableMask && allowShortPress ? tap : 0;
    const uint8_t previousMask = stableMask;
    if (observed != stableMask) {
        stableMask = observed;
        holdStartedAt = now;
        if (stableMask != 0) {
            if (gestureMask == 0) {
                gestureStartedAt = now;
                gestureAllowsShortPress = true;
            }
            gestureMask |= stableMask;
        }
    }
    // A gesture suppressed during playback cannot dispatch a short press on release.
    gestureAllowsShortPress &= allowShortPress;
    // In screens with a hold action, short confirm waits for release.
    if (confirmPending) {
        if (onConfirmHold == nullptr || (stableMask != 0 && stableMask != kConfirm))
            confirmPending = false;
        else {
            const bool held = now - gestureStartedAt >= kLongPressMs;
            if (stableMask == 0 || held) {
                confirmPending = false;
                waitForRelease = stableMask != 0;
                gestureMask = 0;
                const ButtonCallback callback = held ? onConfirmHold :
                                                confirmShortAllowed && gestureAllowsShortPress ? onConfirm : nullptr;
                if (callback != nullptr) {
                    lastShortPressAt = now;
                    if (!confirmShortAllowed && onAnyPress != nullptr) onAnyPress();
                    callback();
                }
            }
            return CheatButtonEvent::None;
        }
    }
    const auto singleKey = [&](uint8_t mask) -> ButtonCallback {
        switch (mask) {
        case kPrevious: return onPrevious;
        case kNext: return onNext;
        case kConfirm: return onConfirm;
        default: return nullptr;
        }
    };
    // Normal single buttons dispatch on the first observed down edge, without
    // debounce or release delay. Wake presses and cheat holds stay consumed.
    if (previousMask == 0 && (stableMask || released) && !waitForRelease && !cheatMode) {
        const bool shortAllowed = (released || gestureAllowsShortPress) &&
            (lastShortPressAt == 0 || now - lastShortPressAt >= cooldownMs);
        if (stableMask == kConfirm && onConfirmHold != nullptr) {
            confirmPending = true;
            confirmShortAllowed = shortAllowed;
            if (shortAllowed && onAnyPress != nullptr) onAnyPress();
            return CheatButtonEvent::None;
        }
        const ButtonCallback callback = shortAllowed ? singleKey(stableMask | released) : nullptr;
        if (callback != nullptr) {
            lastShortPressAt = now;
            if (onAnyPress != nullptr) onAnyPress();
            callback();
        }
    }
    return handleStableInput(now, gestureAllowsShortPress ? singleKey(gestureMask) : nullptr, onAnyPress);
}

CheatButtonEvent ButtonInput::handleStableInput(unsigned long now, ButtonCallback singleKey,
                                                ButtonCallback onAnyPress) {
    if (waitForRelease) {
        if (stableMask == 0) {
            waitForRelease = false;
            gestureMask = 0;
        }
        return CheatButtonEvent::None;
    }
    if (cheatMode && stableMask == 0 && now - modeActivityAt >= kModeTimeoutMs) {
        cheatMode = false;
        gestureMask = 0;
        return CheatButtonEvent::Exited;
    }
    if (stableMask != 0) {
        if (cheatMode)
            modeActivityAt = now;
        if (now - holdStartedAt < kLongPressMs) return CheatButtonEvent::None;
        if (stableMask == kAll && gestureMask == kAll) {
            cheatMode = !cheatMode;
            modeActivityAt = now;
            waitForRelease = true;
            return cheatMode ? CheatButtonEvent::Entered : CheatButtonEvent::Exited;
        }
        if (!cheatMode || gestureMask != stableMask) return CheatButtonEvent::None;
        CheatButtonEvent event = CheatButtonEvent::None;
        // Physical right is previousPin; normal input maps it to OnRightKey.
        if (stableMask == kPrevious)
            event = CheatButtonEvent::SetStageDays;
        else if (stableMask == kNext)
            event = CheatButtonEvent::ResetPet;
        else if (stableMask == kConfirm)
            event = CheatButtonEvent::RestartTft;
        if (event != CheatButtonEvent::None) {
            cheatMode = false;
            waitForRelease = true;
        }
        return event;
    }
    // Cheat-mode single keys wait for release to distinguish their long-hold
    // commands. Normal keys have already dispatched on press, never on release.
    if (cheatMode && singleKey && now - gestureStartedAt < kLongPressMs &&
        (lastShortPressAt == 0 || now - lastShortPressAt >= cooldownMs)) {
        cheatMode = false;
        if (onAnyPress) onAnyPress();
        singleKey();
        lastShortPressAt = now;
        gestureMask = 0;
        return CheatButtonEvent::Exited;
    }
    gestureMask = 0;
    return CheatButtonEvent::None;
}

// The interrupt wakes STOP mode; update() owns all button interpretation.
uint32_t ButtonInput::wakeGeneration() const { return wakeCount; }

#if defined(HAL_EXTI_MODULE_DISABLED)
static inline void wakeOnLines(uint32_t lines) {
    const uint32_t pending = __HAL_GPIO_EXTI_GET_IT(kWakePins & lines);
    __HAL_GPIO_EXTI_CLEAR_IT(pending);
    if (pending) ++wakeCount;
}
#if (C8_WAKE_A | C8_WAKE_B) & 0x0002
extern "C" void EXTI1_IRQHandler() { wakeOnLines(GPIO_PIN_1); }
#endif
#if (C8_WAKE_A | C8_WAKE_B) & 0x03e0
extern "C" void EXTI9_5_IRQHandler() { wakeOnLines(0x03e0U); }
#endif
#if (C8_WAKE_A | C8_WAKE_B) & 0xfc00
extern "C" void EXTI15_10_IRQHandler() { wakeOnLines(0xfc00U); }
#endif
#endif

#if ENABLE_INSTRUCTION_RESPONSE
bool ButtonInput::instructionSample(uint8_t &held, uint8_t &pressed, uint32_t &timestamp) {
    constexpr uint8_t middlePosition = 1;
    constexpr uint8_t middleBit = 1 << middlePosition;
    constexpr uint8_t sideBits = 5;
    timestamp = millis();
    pressed = 0;
    const uint8_t raw = readMask();
    // Board previous is screen-right, next is screen-left.
    const uint8_t positions = ((raw & 2) ? 1 : 0) | ((raw & 4) ? 2 : 0) | ((raw & 1) ? 4 : 0);
    for (uint8_t position = 0; position < 3; ++position) {
        if ((positions ^ instructionObserved) & (1 << position))
            instructionChangedAt[position] = timestamp;
    }
    instructionObserved = positions;
    const uint32_t middleUntil = (positions & middleBit) ? timestamp : instructionChangedAt[middlePosition];
    if (instructionConfirmPending && !(positions & sideBits) &&
        middleUntil - instructionConfirmAt >= kLongPressMs)
        return true;
    const uint8_t candidate = oldestPendingKey(timestamp);
    if (candidate != 3 && timestamp - instructionChangedAt[candidate] >= 20) {
        const uint8_t bit = 1 << candidate;
        if (instructionConfirmPending && (bit & sideBits & positions)) {
            // A side-key press ends the solo gesture. Deliver the middle tap first.
            instructionConfirmPending = false;
            held = instructionStable;
            pressed = middleBit;
            timestamp = instructionConfirmAt;
            return false;
        }
        const uint8_t previous = instructionStable;
        instructionStable = (instructionStable & ~bit) | (positions & bit);
        pressed = instructionStable & ~previous;
        timestamp = instructionChangedAt[candidate];
        if (candidate == middlePosition) {
            // A tap answers at its original press time. A hold only leaves the game.
            if (pressed && !(instructionStable & sideBits)) {
                instructionConfirmPending = true;
                instructionConfirmAt = timestamp;
                pressed = 0;
            } else if (instructionConfirmPending) {
                instructionConfirmPending = false;
                pressed = middleBit;
                timestamp = instructionConfirmAt;
            }
        }
    }
    held = instructionStable;
    return false;
}

uint8_t ButtonInput::oldestPendingKey(uint32_t now) const {
    uint8_t oldest = 3;
    for (uint8_t key = 0; key < 3; ++key)
        if (((instructionObserved ^ instructionStable) & (1 << key)) &&
            (oldest == 3 || now - instructionChangedAt[key] > now - instructionChangedAt[oldest]))
            oldest = key;
    return oldest;
}

uint32_t ButtonInput::instructionPendingAt() const {
    const uint32_t now = millis();
    const uint8_t key = oldestPendingKey(now);
    const uint32_t pendingAt = key == 3 ? now : instructionChangedAt[key];
    if (instructionConfirmPending && now - instructionConfirmAt >= now - pendingAt) return instructionConfirmAt;
    return pendingAt;
}
#endif
