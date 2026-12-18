#include "platform/SessionClock.h"
#include "platform/VoltageMonitor.h"
#include "pet/PetClock.h"
#include <cassert>
#include <cstdio>

int main()
{
    // Alternate RTC and fallback through a millis and an RTC rollover.
    SessionClock clock;
    uint32_t random = 0x31415926, wall = 0, now = UINT32_MAX - 500;
    constexpr uint32_t initial = UINT32_MAX - 12345;
    assert(clock.update(now, true, initial, 1) == 0);
    for (int i = 0; i < 100000; ++i)
    {
        random = 1664525U * random + 1013904223U;
        const uint32_t step = (random >> 16) % 91;
        now += step * 1000;
        wall += step;
        assert(clock.update(now, (random & 8) != 0, initial + wall, 1) == wall);
    }
    puts("[PASS] 100000 whole-second RTC/fallback transitions including counter rollover");
    for (int delta = -5000; delta <= 5000; ++delta)
    {
        VoltageMonitor v;
        const uint32_t t = uint32_t(delta);
        v.begin(t - 100, VoltageState::Normal);
        for (uint32_t d = 0; d <= 5100; d += 100)
        {
            v.observe(t + d, VoltageState::Critical);
            assert(v.shouldStop(t+d) == (d >= (t == 0 ? 5100U : 5000U)));
        }
    }
    puts("[PASS] 10001 low-voltage windows; exact tick 0 uses documented 5100 ms exception");
    // A transient RTC sample moves backwards without changing the clock epoch.
    SessionClock session;
    PetClock pet;
    pet.reset(session.update(0,true,1000,1));
    const auto back = session.update(100,true,900,1);
    const auto recovered = session.update(1000,true,1001,1);
    pet.observe(recovered);
    const bool ok = back == 0 && recovered == 1 && pet.due() == 0;
    printf("[%s] same epoch 1000 -> 900 -> 1001 in 1 s: elapsed=%u s, days due=%u\n",
           ok ? "PASS" : "FAIL", unsigned(recovered), unsigned(pet.due()));
    SessionClock unstable;
    assert(unstable.update(0, true, 1000, 1) == 0);
    assert(unstable.update(1000, true, 900, 1) == 1);
    assert(unstable.update(2100, false, 0, 1) == 2);
    assert(unstable.update(3100, true, 902, 1) == 3);
    assert(unstable.update(4100, true, 1004, 1) == 4);
    assert(unstable.update(4200, true, 7, 2) == 4);
    assert(unstable.update(4300, true, 1807, 2) == 1804);
    puts("[PASS] repeated rollback, fallback, valid recovery, epoch change and STOP");
    return ok ? 0 : 1;
}
