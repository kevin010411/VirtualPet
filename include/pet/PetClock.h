#pragma once
#include <stdint.h>

// Unsigned subtraction retains partial days across STOP and counter rollover.
class PetClock
{
public:
    void reset(uint32_t seconds)
    {
        boundary = target = seconds;
        paused = primed = false;
        started = true;
    }
    void stop() { started = false; }
    void startIfNeeded(uint32_t seconds)
    {
        if (!started) reset(seconds);
    }
    // The first day must settle all events before we can skip stable days.
    bool canSkipDays() const { return primed && due() > 1; }
    bool caughtUp(uint32_t seconds)
    {
        observe(seconds);
        if (pending()) return false;
        primed = false;
        return true;
    }
    void observe(uint32_t seconds)
    {
        if (!paused && !pending()) target = seconds;
    }
    void pause(uint32_t seconds)
    {
        if (paused) return;
        observe(seconds);
        pausedAt = seconds;
        paused = true;
    }
    void resume(uint32_t seconds)
    {
        if (!paused) return;
        const uint32_t elapsed = seconds - pausedAt;
        boundary += elapsed;
        target += elapsed;
        paused = false;
    }
    uint32_t due() const { return paused ? 0U : (target - boundary) / 2U; }
    bool pending() const { return due() != 0; }
    void consume(uint32_t days = 1)
    {
        const uint32_t available = due();
        primed = days != 0 && available != 0;
        boundary += 2U * (days < available ? days : available);
    }
private:
    uint32_t boundary = 0;
    uint32_t target = 0;
    uint32_t pausedAt = 0;
    bool paused = false, started = false, primed = false;
};
