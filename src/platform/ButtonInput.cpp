#include "platform/ButtonInput.h"

namespace
{
constexpr uint8_t kPrevious = 1;
constexpr uint8_t kNext = 2;
constexpr uint8_t kConfirm = 4;
constexpr uint8_t kAll = kPrevious | kNext | kConfirm;
constexpr unsigned long kLongPressMs = 2000;
constexpr unsigned long kModeTimeoutMs = 30000;
}

ButtonInput::ButtonInput(int previousPinValue, int nextPinValue, int confirmPinValue, unsigned long cooldownMsValue)
    : previousPin(previousPinValue), nextPin(nextPinValue),
      confirmPin(confirmPinValue), cooldownMs(cooldownMsValue)
{
}

void ButtonInput::begin()
{
    pinMode(previousPin, INPUT_PULLUP);
    pinMode(confirmPin, INPUT_PULLUP);
    pinMode(nextPin, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(confirmPin), handleWakeInterrupt, FALLING);
    attachInterrupt(digitalPinToInterrupt(nextPin), handleWakeInterrupt, FALLING);
    attachInterrupt(digitalPinToInterrupt(previousPin), handleWakeInterrupt, FALLING);
}

void ButtonInput::clearFlags()
{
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

uint8_t ButtonInput::readMask() const
{
#if defined(STM32F103xB) && defined(GPIOA)
    if (previousPin == PA10 && nextPin == PA12 && confirmPin == PA11)
    {
        const uint32_t pressed = ~GPIOA->IDR;
        return ((pressed >> 10) & kPrevious) | ((pressed >> 11) & kNext) |
               ((pressed >> 9) & kConfirm);
    }
#endif
    return (digitalRead(previousPin) == LOW ? kPrevious : 0) |
           (digitalRead(nextPin) == LOW ? kNext : 0) |
           (digitalRead(confirmPin) == LOW ? kConfirm : 0);
}

bool ButtonInput::takeDeathPress()
{
    const uint8_t observed = readMask();
    const bool pressed = !waitForRelease && stableMask == 0 && observed != 0;
    stableMask = observed;
    cheatMode = false;
    gestureMask = 0;
    if (observed == 0) waitForRelease = false;
    if (pressed) waitForRelease = true;
    return pressed;
}

CheatButtonEvent ButtonInput::update(ButtonCallback onPrevious,
                                     ButtonCallback onNext,
                                     ButtonCallback onConfirm,
                                     ButtonCallback onAnyPress,
                                     ButtonCallback onConfirmHold,
                                     bool allowShortPress)
{
    const unsigned long now = millis();
    const uint8_t observed = readMask();
    const uint8_t previousMask = stableMask;
    if (observed != stableMask)
    {
        stableMask = observed;
        holdStartedAt = now;
        if (stableMask != 0)
        {
            if (gestureMask == 0)
            {
                gestureStartedAt = now;
                gestureAllowsShortPress = true;
            }
            gestureMask |= stableMask;
        }
    }
    // A gesture suppressed during playback cannot dispatch a short press on release.
    gestureAllowsShortPress &= allowShortPress;
    // In screens with a hold action, short confirm waits for release.
    if (confirmPending)
    {
        if (onConfirmHold == nullptr || (stableMask != 0 && stableMask != kConfirm))
            confirmPending = false;
        else
        {
            const bool held = now - gestureStartedAt >= kLongPressMs;
            if (stableMask == 0 || held)
            {
                confirmPending = false;
                waitForRelease = stableMask != 0;
                gestureMask = 0;
                const ButtonCallback callback = held ? onConfirmHold :
                                                confirmShortAllowed && gestureAllowsShortPress ? onConfirm : nullptr;
                if (callback != nullptr)
                {
                    lastShortPressAt = now;
                    if (!confirmShortAllowed && onAnyPress != nullptr) onAnyPress();
                    callback();
                }
            }
            return CheatButtonEvent::None;
        }
    }
    const auto singleKey = [&](uint8_t mask) -> ButtonCallback {
        switch (mask)
        {
        case kPrevious: return onPrevious;
        case kNext: return onNext;
        case kConfirm: return onConfirm;
        default: return nullptr;
        }
    };
    // Normal single buttons dispatch on the first observed down edge, without
    // debounce or release delay. Wake presses and cheat holds stay consumed.
    if (previousMask == 0 && stableMask != 0 && !waitForRelease && !cheatMode)
    {
        const bool shortAllowed = gestureAllowsShortPress &&
            (lastShortPressAt == 0 || now - lastShortPressAt >= cooldownMs);
        if (stableMask == kConfirm && onConfirmHold != nullptr)
        {
            confirmPending = true;
            confirmShortAllowed = shortAllowed;
            if (shortAllowed && onAnyPress != nullptr) onAnyPress();
            return CheatButtonEvent::None;
        }
        const ButtonCallback callback = shortAllowed ? singleKey(stableMask) : nullptr;
        if (callback != nullptr)
        {
            lastShortPressAt = now;
            if (onAnyPress != nullptr) onAnyPress();
            callback();
        }
    }
    return handleStableInput(now, gestureAllowsShortPress ? singleKey(gestureMask) : nullptr, onAnyPress);
}

CheatButtonEvent ButtonInput::handleStableInput(unsigned long now,
                                                ButtonCallback singleKey,
                                                ButtonCallback onAnyPress)
{
    if (waitForRelease)
    {
        if (stableMask == 0)
        {
            waitForRelease = false;
            gestureMask = 0;
        }
        return CheatButtonEvent::None;
    }
    if (cheatMode && stableMask == 0 && now - modeActivityAt >= kModeTimeoutMs)
    {
        cheatMode = false;
        gestureMask = 0;
        return CheatButtonEvent::Exited;
    }
    if (stableMask != 0)
    {
        if (cheatMode)
            modeActivityAt = now;
        if (now - holdStartedAt < kLongPressMs)
            return CheatButtonEvent::None;
        if (stableMask == kAll && gestureMask == kAll)
        {
            cheatMode = !cheatMode;
            modeActivityAt = now;
            waitForRelease = true;
            return cheatMode ? CheatButtonEvent::Entered : CheatButtonEvent::Exited;
        }
        if (!cheatMode || gestureMask != stableMask)
            return CheatButtonEvent::None;
        CheatButtonEvent event = CheatButtonEvent::None;
        // Physical right is previousPin; normal input maps it to OnRightKey.
        if (stableMask == kPrevious)
            event = CheatButtonEvent::SetStageDays;
        else if (stableMask == kNext)
            event = CheatButtonEvent::ResetPet;
        else if (stableMask == kConfirm)
            event = CheatButtonEvent::RestartTft;
        if (event != CheatButtonEvent::None)
        {
            cheatMode = false;
            waitForRelease = true;
        }
        return event;
    }
    // Cheat-mode single keys wait for release to distinguish their long-hold
    // commands. Normal keys have already dispatched on press, never on release.
    if (cheatMode && singleKey && now - gestureStartedAt < kLongPressMs &&
        (lastShortPressAt == 0 || now - lastShortPressAt >= cooldownMs))
    {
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
volatile uint32_t ButtonInput::wakeCount = 0;
void ButtonInput::handleWakeInterrupt() { ++wakeCount; }

#if ENABLE_INSTRUCTION_RESPONSE
bool ButtonInput::instructionSample(uint8_t &held, uint8_t &pressed, uint32_t &timestamp)
{
    constexpr uint8_t middlePosition = 1;
    constexpr uint8_t middleBit = 1 << middlePosition;
    constexpr uint8_t sideBits = 5;
    timestamp = millis();
    pressed = 0;
    const uint8_t raw = readMask();
    // Board previous is screen-right, next is screen-left.
    const uint8_t positions = ((raw & 2) ? 1 : 0) | ((raw & 4) ? 2 : 0) | ((raw & 1) ? 4 : 0);
    for (uint8_t position = 0; position < 3; ++position)
    {
        if ((positions ^ instructionObserved) & (1 << position))
            instructionChangedAt[position] = timestamp;
    }
    instructionObserved = positions;
    const uint32_t middleUntil = (positions & middleBit) ? timestamp : instructionChangedAt[middlePosition];
    if (instructionConfirmPending && !(positions & sideBits) &&
        middleUntil - instructionConfirmAt >= kLongPressMs)
        return true;
    const uint8_t candidate = oldestPendingKey(timestamp);
    if (candidate != 3 && timestamp - instructionChangedAt[candidate] >= 20)
    {
        const uint8_t bit = 1 << candidate;
        if (instructionConfirmPending && (bit & sideBits & positions))
        {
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
        if (candidate == middlePosition)
        {
            // A tap answers at its original press time. A hold only leaves the game.
            if (pressed && !(instructionStable & sideBits))
            {
                instructionConfirmPending = true;
                instructionConfirmAt = timestamp;
                pressed = 0;
            }
            else if (instructionConfirmPending)
            {
                instructionConfirmPending = false;
                pressed = middleBit;
                timestamp = instructionConfirmAt;
            }
        }
    }
    held = instructionStable;
    return false;
}

uint8_t ButtonInput::oldestPendingKey(uint32_t now) const
{
    uint8_t oldest = 3;
    for (uint8_t key = 0; key < 3; ++key)
        if (((instructionObserved ^ instructionStable) & (1 << key)) &&
            (oldest == 3 || now - instructionChangedAt[key] > now - instructionChangedAt[oldest]))
            oldest = key;
    return oldest;
}

uint32_t ButtonInput::instructionPendingAt() const
{
    const uint32_t now = millis();
    const uint8_t key = oldestPendingKey(now);
    const uint32_t pendingAt = key == 3 ? now : instructionChangedAt[key];
    if (instructionConfirmPending && now - instructionConfirmAt >= now - pendingAt)
        return instructionConfirmAt;
    return pendingAt;
}
#endif
