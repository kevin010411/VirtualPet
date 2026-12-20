#include <cassert>
#include "platform/ButtonInput.h"

static unsigned long clockMs = 1000;
static int pins[3] = {HIGH, HIGH, HIGH};
static int shorts[3] = {};
static int beeps = 0;
static void (*wakeInterrupt)() = nullptr;

unsigned long millis() { return clockMs; }
int digitalRead(int pin) { return pins[pin]; }
void pinMode(int, int) {}
int digitalPinToInterrupt(int pin) { return pin; }
void attachInterrupt(int, void (*callback)(), int) { wakeInterrupt = callback; }
void previous() { ++shorts[0]; }
void next() { ++shorts[1]; }
void confirm() { ++shorts[2]; }
void beep() { ++beeps; }
static int backs = 0;
void back() { ++backs; }

static CheatButtonEvent tick(ButtonInput &input, unsigned long ms = 1)
{
    clockMs += ms;
    return input.update(previous, next, confirm, beep);
}

static void releaseAll(ButtonInput &input)
{
    pins[0] = pins[1] = pins[2] = HIGH;
    tick(input);
}

static void enterCheat(ButtonInput &input)
{
    pins[0] = pins[1] = pins[2] = LOW;
    tick(input);
    assert(tick(input, 2000) == CheatButtonEvent::Entered);
    releaseAll(input);
}

int main()
{
    ButtonInput input(0, 1, 2, 250);
    input.begin();
    assert(wakeInterrupt != nullptr && input.wakeGeneration() == 0);
    wakeInterrupt();
    input.clearFlags();
    assert(input.wakeGeneration() == 1);
    pins[2] = LOW;
    input.sampleDuringWork();
    pins[2] = HIGH;
    assert(input.mountRetryPending());
    pins[0] = LOW;
    input.sampleDuringWork();
    assert(!input.mountRetryPending());
    pins[0] = HIGH;
    pins[2] = LOW;
    input.clearFlags();
    input.sampleDuringWork();
    assert(!input.mountRetryPending());
    pins[2] = HIGH;
    input.clearFlags();
    assert(!input.mountRetryPending());
    pins[1] = LOW;
    input.sampleDuringWork();
    input.sampleDuringWork();
    pins[1] = HIGH;
    tick(input);
    tick(input, 300);
    assert(shorts[1] == 1 && !input.pendingPress());
    pins[1] = LOW;
    input.sampleDuringWork();
    pins[1] = HIGH;
    input.clearFlags();
    tick(input, 300);
    assert(shorts[1] == 1);
    pins[1] = LOW;
    input.sampleDuringWork();
    pins[1] = HIGH;
    input.update(previous, next, confirm, beep, nullptr, false);
    tick(input, 300);
    assert(shorts[1] == 1);

    tick(input, 300);
    pins[2] = LOW;
    input.sampleDuringWork();
    pins[2] = HIGH;
    input.update(previous, next, confirm, beep, back);
    assert(shorts[2] == 1 && !input.confirmHoldPending() && !input.isDebouncedHeld());
    clockMs += 2100;
    input.update(previous, next, confirm, beep, back);
    assert(backs == 0 && shorts[2] == 1);
    pins[1] = pins[2] = LOW;
    input.sampleDuringWork();
    pins[1] = pins[2] = HIGH;
    input.update(previous, next, confirm, beep, back);
    assert(shorts[1] == 1 && shorts[2] == 1);

    for (int pin = 0; pin < 3; ++pin)
    {
        tick(input, 250);
        const int before = shorts[pin];
        const int beepsBefore = beeps;
        pins[pin] = LOW;
        tick(input); // Dispatch after 1 ms, before release or a 30 ms wait.
        assert(shorts[pin] == before + 1 && beeps == beepsBefore + 1);
        assert(input.isHeld() && input.isDebouncedHeld());
        tick(input, 2001); // Holding cannot repeat an ordinary command.
        assert(shorts[pin] == before + 1);
        releaseAll(input);
        assert(shorts[pin] == before + 1);
        assert(!input.isHeld() && !input.isDebouncedHeld());
    }

    const int confirmsBefore = shorts[2];
    pins[2] = LOW;
    tick(input);
    assert(shorts[2] == confirmsBefore + 1);
    releaseAll(input);
    pins[2] = LOW;
    tick(input);
    releaseAll(input);
    assert(shorts[2] == confirmsBefore + 1); // Keep the 250 ms interval.
    tick(input, 250);
    pins[2] = LOW;
    tick(input);
    assert(shorts[2] == confirmsBefore + 2);
    releaseAll(input);

    pins[2] = LOW;
    input.clearFlags(); // A wake press is consumed, including its release.
    tick(input, 250);
    releaseAll(input);
    assert(shorts[2] == confirmsBefore + 2);

    const CheatButtonEvent commands[] = {CheatButtonEvent::SetStageDays,
        CheatButtonEvent::ResetPet, CheatButtonEvent::RestartTft};
    for (int pin = 0; pin < 3; ++pin)
    {
        const int before = shorts[pin];
        enterCheat(input);
        pins[pin] = LOW;
        tick(input);
        assert(shorts[pin] == before);
        assert(tick(input, 2000) == commands[pin]);
        assert(tick(input, 100) == CheatButtonEvent::None);
        releaseAll(input);
        assert(shorts[pin] == before);
    }

    enterCheat(input);
    assert(tick(input, 30001) == CheatButtonEvent::Exited);
    enterCheat(input);
    const int previousBefore = shorts[0];
    pins[0] = LOW;
    tick(input);
    assert(shorts[0] == previousBefore);
    pins[0] = HIGH;
    assert(tick(input) == CheatButtonEvent::Exited);
    assert(shorts[0] == previousBefore + 1);

    const auto foregroundTick = [&](unsigned long ms)
    {
        clockMs += ms;
        assert(input.update(previous, next, confirm, beep, back) == CheatButtonEvent::None);
    };
    const int beforeForeground = shorts[2];
    pins[2] = LOW;
    foregroundTick(251);
    foregroundTick(1999);
    assert(shorts[2] == beforeForeground && backs == 0);
    foregroundTick(1);
    foregroundTick(2000);
    pins[2] = HIGH;
    foregroundTick(1);
    assert(shorts[2] == beforeForeground && backs == 1);

    pins[2] = LOW;
    foregroundTick(251);
    assert(shorts[2] == beforeForeground);
    pins[2] = HIGH;
    foregroundTick(100);
    assert(shorts[2] == beforeForeground + 1 && backs == 1);

    pins[2] = LOW;
    tick(input, 251); // Opens the menu through the normal on-press path.
    foregroundTick(2000);
    pins[2] = HIGH;
    foregroundTick(1);
    assert(shorts[2] == beforeForeground + 2 && backs == 1);

    pins[2] = LOW;
    foregroundTick(251);
    tick(input, 500); // The screen ends while the key is down.
    releaseAll(input);
    assert(shorts[2] == beforeForeground + 2 && backs == 1);

    pins[1] = LOW;
    foregroundTick(251);
    pins[1] = HIGH;
    foregroundTick(1);
    pins[2] = LOW;
    foregroundTick(1); // Hold during the prior short press's cooldown.
    assert(input.confirmHoldPending());
    foregroundTick(1999);
    assert(input.confirmHoldPending() && backs == 1);
    foregroundTick(1);
    assert(!input.confirmHoldPending() && backs == 2);
    pins[2] = HIGH;
    foregroundTick(1);
    assert(shorts[2] == beforeForeground + 2);

    const auto playbackTick = [&](unsigned long ms = 1)
    {
        clockMs += ms;
        return input.update(previous, next, confirm, beep, back, false);
    };
    const int beforePlaybackBeeps = beeps;
    for (int pin = 0; pin < 3; ++pin)
    {
        const int before = shorts[pin];
        pins[pin] = LOW;
        assert(playbackTick(251) == CheatButtonEvent::None);
        pins[pin] = HIGH;
        foregroundTick(1); // Playback finishes before the release is sampled.
        assert(shorts[pin] == before);
    }
    assert(beeps == beforePlaybackBeeps);

    pins[2] = LOW;
    assert(playbackTick() == CheatButtonEvent::None);
    assert(playbackTick(2000) == CheatButtonEvent::None);
    assert(backs == 3 && shorts[2] == beforeForeground + 2);
    releaseAll(input);

    pins[0] = pins[1] = pins[2] = LOW;
    assert(playbackTick() == CheatButtonEvent::None);
    assert(playbackTick(2000) == CheatButtonEvent::Entered);
    releaseAll(input);
    pins[0] = LOW;
    assert(playbackTick() == CheatButtonEvent::None);
    assert(playbackTick(2000) == CheatButtonEvent::SetStageDays);
    releaseAll(input);
}
