#include <assert.h>
#include <limits.h>

#include "pet/PetBehaviorStatSlot.h"
#include "pet/RuntimeValueResolver.h"

namespace
{
RuntimeValueContext petContext(const uint32_t *values, uint16_t activeMask)
{
    RuntimeValueContext context = {};
    context.petStats = values;
    context.activePetStatMask = activeMask;
    context.stageDays = 0;
    return context;
}

void testStageBoundaries()
{
    uint32_t values[1] = {};
    RuntimeValueContext context = petContext(values, 1U);
    int64_t value = -1;

    context.stageDays = 0;
    assert(resolveRuntimeValue(kRuntimeValueStageDays, context, value));
    assert(value == 0);
    context.stageDays = 3650;
    assert(resolveRuntimeValue(kRuntimeValueStageDays, context, value));
    assert(value == 3650);
    assert(matchesRuntimeRange(
        {kRuntimeValueStageDays, 0, 3650}, context));
    assert(matchesRuntimeRange(
        {kRuntimeValueStageDays, 3650, 3650}, context));
    assert(!matchesRuntimeRange(
        {kRuntimeValueStageDays, 3651, 3650}, context));
    context.stageDays = static_cast<uint32_t>(INT32_MAX) + 1U;
    assert(!resolveRuntimeValue(kRuntimeValueStageDays, context, value));
}

void testInvalidReferencesFailClosed()
{
    PetBehaviorConfig config = {};
    config.statCount = 1;
    config.stats[0].active = true;
    config.stats[0].minValue = 0;
    config.stats[0].maxValue = 10;
    uint32_t values[1] = {5};
    RuntimeValueContext context = petContext(values, activePetBehaviorStatMask(config));
    int64_t value = 0;

    assert(!resolveRuntimeValue(99, context, value));
    assert(!matchesRuntimeRange(
        {runtimeValueIdForPetStat(0), 10, -10}, context));
    config.stats[0].active = false;
    context.activePetStatMask = activePetBehaviorStatMask(config);
    assert(!resolveRuntimeValue(runtimeValueIdForPetStat(0), context, value));
    context.petStats = nullptr;
    assert(!resolveRuntimeValue(runtimeValueIdForPetStat(0), context, value));
}

void testAppearanceReferences()
{
    RuntimeValueContext context{};
    assert(!matchesRuntimeRange({kRuntimeValueSpeciesSlot, 1, 2}, context));
    context.speciesSlot = 2;
    context.outfitSlot = 8;
    assert(matchesRuntimeRange({kRuntimeValueSpeciesSlot, 1, 2}, context));
    assert(matchesRuntimeRange({kRuntimeValueOutfitSlot, 8, 8}, context));
    assert(!matchesRuntimeRange({kRuntimeValueOutfitSlot, 0, 7}, context));
}
} // namespace

int main()
{
    testStageBoundaries();
    testInvalidReferencesFailClosed();
    testAppearanceReferences();
    return 0;
}
