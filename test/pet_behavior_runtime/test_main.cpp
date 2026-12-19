#include <assert.h>
#include <limits.h>
#include <initializer_list>
#include <string.h>
#include "pet/PetBehaviorRuntimeRules.h"

namespace
{
using Operation = PetBehaviorEffectOperation;
uint16_t randomValue;
uint16_t randomBound;
uint16_t deterministicRandom(uint16_t bound)
{
    randomBound = bound;
    return randomValue;
}

PetBehaviorConfig behaviorConfig()
{
    PetBehaviorConfig config = {};
    config.stats[0] = {true, 10, 0, 20, -7};
    config.stats[3] = {true, 100, 0, 100, 50};
    config.statCount = 2;
    config.actions[2].active = true;
    config.actions[2].outcomeCount = 1;
    config.actionOutcomes[0].animationPlayback = {{1, 1, 4}, 5};
    config.actionOutcomeCount = 1;
    config.actionCount = 1;
    return config;
}

void assertRejected(const PetBehaviorConfig &config, uint8_t actionSlot = 2)
{
    PetStatSnapshot state = {};
    initializePetBehaviorStats(config, state);
    const PetStatSnapshot before = state;
    PetBehaviorDailyChangePauses pauses = {};
    pauses.remainingDays[0] = 8;
    const auto beforePauses = pauses;
    PetBehaviorActionPlayback playback = {};
    assert(!applyPetBehaviorAction(config, actionSlot, state, pauses, playback, deterministicRandom));
    assert(memcmp(&state, &before, sizeof(state)) == 0);
    assert(memcmp(&pauses, &beforePauses, sizeof(pauses)) == 0);
}

void testDailyChangesAndSparseStats()
{
    const auto config = behaviorConfig();
    PetStatSnapshot state = {};
    PetBehaviorDailyChangePauses pauses = {};
    state.customStats[1] = 77;
    initializePetBehaviorStats(config, state);
    assert(state.customStats[0] == 10 && state.customStats[1] == 77 && state.customStats[3] == 100);
    applyPetBehaviorDailyChanges(config, state, pauses);
    assert(state.customStats[0] == 3 && state.customStats[3] == 100);
}

void testBatchDailyChangesAndBoundaries()
{
    // Compare arithmetic batches with independent single-day clamping,
    // including pauses, sparse slots, extreme deltas and long sleep intervals.
    auto config = behaviorConfig();
    for (int delta : {-32768, -7, -1, 0, 1, 7, 32767})
    for (uint32_t days : {1U, 3U, 255U, 100000U, UINT32_MAX})
    {
        config.stats[0] = {true, 10, 0, 20, static_cast<int16_t>(delta)};
        PetStatSnapshot batch = {}, expected = {};
        initializePetBehaviorStats(config, batch);
        expected = batch;
        PetBehaviorDailyChangePauses pauses = {}, reference = {};
        pauses.remainingDays[0] = reference.remainingDays[0] = 3;
        applyPetBehaviorDailyChanges(config, batch, pauses, days);
        // After 1000 days every tested nonzero slope is clamped and pause expired.
        const uint32_t iterations = days < 1000 ? days : 1000;
        for (uint32_t day = 0; day < iterations; ++day)
            for (uint8_t slot = 0; slot < kPetBehaviorSlotCount; ++slot)
            {
                const auto &stat = config.stats[slot];
                if (!stat.active) continue;
                if (reference.remainingDays[slot]) { --reference.remainingDays[slot]; continue; }
                const int64_t next = expected.customStats[slot] + stat.dailyChange;
                expected.customStats[slot] = next < stat.minValue ? stat.minValue :
                    next > stat.maxValue ? stat.maxValue : next;
            }
        assert(memcmp(batch.customStats, expected.customStats, sizeof(batch.customStats)) == 0);
        assert(memcmp(&pauses, &reference, sizeof(pauses)) == 0);
    }

    config.stats[0] = {true, 10, 0, 20, -1};
    PetStatSnapshot state = {};
    initializePetBehaviorStats(config, state);
    PetBehaviorDailyChangePauses pauses = {};
    const RuntimeRangePredicate narrow = {runtimeValueIdForPetStat(0), 5, 5};
    assert(petBehaviorRangeChangeDays(config, state, pauses, narrow, 100) == 5);
    state.customStats[0] = 5;
    assert(petBehaviorRangeChangeDays(config, state, pauses, narrow, 100) == 1);
    state.customStats[0] = 0;
    assert(petBehaviorRangeChangeDays(config, state, pauses, narrow, 100) == 100);
    config.stats[0].dailyChange = 1;
    assert(petBehaviorRangeChangeDays(config, state, pauses, narrow, 100) == 5);
    assert(petBehaviorRangeChangeDays(config, state, pauses,
        {runtimeValueIdForPetStat(0), INT32_MIN, INT32_MAX}, 100) == 100);
    pauses.remainingDays[0] = 3;
    assert(petBehaviorCatchUpDays(config, state, pauses, 100) == 3);
    state.stage_days = 0;
    assert(petBehaviorRangeChangeDays(config, state, pauses, {0, 7, 7}, 100) == 7);
    state.stage_days = 7;
    assert(petBehaviorRangeChangeDays(config, state, pauses, {0, 7, 7}, 100) == 1);
    state.stage_days = 864000;
    assert(petBehaviorRangeChangeDays(config, state, pauses, {0, 864000, INT32_MAX}, 100) == 100);
}

void testWideStatBinsAndCrossings()
{
    // Independent host formula covers both the native divide and the wide product.
    for (uint64_t span : {17ULL, 65537ULL, 2147483649ULL, 4294967295ULL, 4294967296ULL})
    for (unsigned levels = 1; levels <= 256 && levels <= span; ++levels)
    for (unsigned bin = 0; bin <= levels; ++bin)
    {
        const int64_t minimum = 100;
        const int64_t boundary = (span * bin + levels - 1) / levels;
        for (int64_t offset : {boundary - 1, boundary, boundary + 1})
        {
            const unsigned expected = offset <= 0 ? 0 : uint64_t(offset) >= span ? levels - 1 :
                uint64_t(offset) * levels / span;
            assert(quantizeRuntimeValue(minimum + offset, minimum, minimum + span - 1, levels) == expected);
        }
    }

    auto config = behaviorConfig();
    PetStatSnapshot snapshot = {};
    PetBehaviorDailyChangePauses pauses = {};
    for (int sign : {-1, 1})
    for (uint32_t step : {1U, 2U, 7U, 2147483648U, UINT32_MAX})
    {
        config.stats[0] = {true, 0, 0, UINT32_MAX, int64_t(sign) * step};
        const uint32_t target = sign > 0 ? UINT32_MAX : 0;
        snapshot.customStats[0] = ~target;
        const uint32_t days = (uint64_t(UINT32_MAX) + step - 1) / step;
        assert(petBehaviorRangeChangeDays(config, snapshot, pauses,
            {runtimeValueIdForPetStat(0), target, target}, UINT32_MAX) == days);
        applyPetBehaviorDailyChanges(config, snapshot, pauses, days - 1);
        assert(snapshot.customStats[0] != target);
        applyPetBehaviorDailyChanges(config, snapshot, pauses, 1);
        assert(snapshot.customStats[0] == target);
    }
}

void testAnimationOnlyAndOwnedEffects()
{
    auto config = behaviorConfig();
    config.actions[2].suspendDailyChangeDays = 3;
    PetStatSnapshot state = {};
    PetBehaviorDailyChangePauses pauses = {};
    initializePetBehaviorStats(config, state);
    PetBehaviorActionPlayback playback = {};
    assert(applyPetBehaviorAction(config, 2, state, pauses, playback));
    assert(state.customStats[0] == 10 && playback.animation.animationId == 4 && playback.playbackCount == 5);
    assert(pauses.remainingDays[0] == 0 && pauses.remainingDays[3] == 0);

    // Invalid effects outside the selected Outcome must never be visited.
    config.actionEffects[0] = {254, Operation::Change, 1};
    config.actionEffects[1] = {0, Operation::Change, INT16_MAX};
    config.actionEffects[2] = {3, Operation::Set, 0};
    config.actionEffects[3] = {254, Operation::Change, 1};
    config.actionEffectCount = 4;
    config.actionOutcomes[0].firstEffect = 1;
    config.actionOutcomes[0].effectCount = 2;
    config.actions[2].suspendDailyChangeDays = 3;
    pauses.remainingDays[0] = 8;
    assert(applyPetBehaviorAction(config, 2, state, pauses, playback));
    assert(state.customStats[0] == 20 && state.customStats[3] == 0);
    assert(pauses.remainingDays[0] == 8 && pauses.remainingDays[3] == 3);
    playback = {}; // Playback failure after commit cannot undo the effects.
    applyPetBehaviorDailyChanges(config, state, pauses);
    assert(state.customStats[0] == 20 && state.customStats[3] == 0);
    assert(pauses.remainingDays[0] == 7 && pauses.remainingDays[3] == 2);

    // A clamped effect still starts and refreshes the target's suspension.
    config.actionOutcomes[0].effectCount = 1;
    pauses = {};
    assert(applyPetBehaviorAction(config, 2, state, pauses, playback));
    assert(pauses.remainingDays[0] == 3);
    applyPetBehaviorDailyChanges(config, state, pauses);
    assert(pauses.remainingDays[0] == 2);
    assert(applyPetBehaviorAction(config, 2, state, pauses, playback));
    assert(pauses.remainingDays[0] == 3);
    config.actionEffects[1] = {0, Operation::Set, 20};
    pauses.remainingDays[0] = 1;
    assert(applyPetBehaviorAction(config, 2, state, pauses, playback));
    assert(state.customStats[0] == 20 && pauses.remainingDays[0] == 3);
    config.actionEffects[1] = {0, Operation::Change, -10};
    state.customStats[0] = 0;
    pauses.remainingDays[0] = 1;
    assert(applyPetBehaviorAction(config, 2, state, pauses, playback));
    assert(state.customStats[0] == 0 && pauses.remainingDays[0] == 3);
    config.actions[2].suspendDailyChangeDays = 0;
    assert(applyPetBehaviorAction(config, 2, state, pauses, playback));
    assert(pauses.remainingDays[0] == 3);
}

void testRejectedEffectsAreAtomic()
{
    auto config = behaviorConfig();
    assertRejected(config, 7);
    assertRejected(config, 255);
    config.actionEffects[0] = {0, Operation::Change, 5};
    config.actionEffects[1] = {254, Operation::Change, 1};
    config.actionEffectCount = 2;
    config.actionOutcomes[0].effectCount = 2;
    config.actions[2].suspendDailyChangeDays = 255;
    assertRejected(config);
    config.actionEffects[1].statSlot = 0; // Duplicate Stat after an otherwise valid effect.
    assertRejected(config);
    config.actionEffects[1].statSlot = 1; // Inactive Stat.
    assertRejected(config);
    config.actionOutcomes[0].firstEffect = 2;
    assertRejected(config);
    config.actionOutcomes[0].firstEffect = 255;
    assertRejected(config);
    config.actionOutcomes[0].firstEffect = 0;
    config.actionEffectCount = 255;
    assertRejected(config);
    config.actions[2].firstOutcome = 255;
    assertRejected(config);
    config.actions[2].firstOutcome = 0;
    config.actions[2].outcomeCount = 0;
    assertRejected(config);
}

void testConditionalUsesOwnedRangePriorityAndPreEffectValues()
{
    auto config = behaviorConfig();
    auto &action = config.actions[2];
    action.mode = PetBehaviorActionMode::ConditionalAnimation;
    action.suspendDailyChangeDays = 3;
    action.firstCondition = 1;
    action.conditionCount = 2;
    config.actionConditionCount = 4;
    config.actionConditions[0] = {{runtimeValueIdForPetStat(0), -20, 20}, {{1, 1, 9}, 1}, 0};
    config.actionConditions[1] = {{runtimeValueIdForPetStat(0), 10, 10}, {{1, 1, 6}, 2}, 5};
    config.actionConditions[2] = {{runtimeValueIdForPetStat(0), 10, 10}, {{1, 1, 7}, 3}, 2};
    config.actionConditions[3] = config.actionConditions[0];
    config.actionEffects[0] = {0, Operation::Set, 5};
    config.actionEffectCount = 1;
    config.actionOutcomes[0].effectCount = 1;
    PetStatSnapshot state = {};
    initializePetBehaviorStats(config, state);
    PetBehaviorDailyChangePauses pauses = {};
    PetBehaviorActionPlayback playback = {};
    assert(applyPetBehaviorAction(config, 2, state, pauses, playback));
    assert(playback.animation.animationId == 7 && playback.playbackCount == 3);
    assert(state.customStats[0] == 5);
    applyPetBehaviorDailyChanges(config, state, pauses);
    assert(pauses.remainingDays[0] == 2);
    assert(applyPetBehaviorAction(config, 2, state, pauses, playback));
    assert(!playback.animation.valid() && playback.playbackCount == 0);
    assert(pauses.remainingDays[0] == 3 && pauses.remainingDays[3] == 0);
    action.hasFallbackAnimation = true;
    assert(applyPetBehaviorAction(config, 2, state, pauses, playback));
    assert(playback.animation.animationId == 4);
    action.firstCondition = 255;
    assertRejected(config);
}

void testWeightedOutcomeBoundariesAndEffects()
{
    auto config = behaviorConfig();
    auto &action = config.actions[2];
    action.mode = PetBehaviorActionMode::RandomOutcome;
    action.suspendDailyChangeDays = 4;
    action.firstOutcome = 1;
    action.outcomeCount = 3;
    config.actionOutcomeCount = 4;
    config.actionOutcomes[0].weight = 100; // Another Action's Outcome.
    for (uint8_t index = 0; index < 3; ++index)
    {
        auto &outcome = config.actionOutcomes[index + 1];
        outcome.animationPlayback = {{1, 1, static_cast<uint16_t>(10 + index)}, 1};
        outcome.weight = static_cast<uint8_t>((index + 1) * 10);
        outcome.firstEffect = index;
        outcome.effectCount = 1;
        config.actionEffects[index] = {0, Operation::Set, static_cast<int16_t>(index)};
    }
    config.actionEffectCount = 3;
    const uint16_t samples[] = {0, 9, 10, 29, 30, 59};
    for (uint8_t index = 0; index < 6; ++index)
    {
        randomValue = samples[index];
        PetStatSnapshot state = {};
        PetBehaviorDailyChangePauses pauses = {};
        PetBehaviorActionPlayback playback = {};
        assert(applyPetBehaviorAction(config, 2, state, pauses, playback, deterministicRandom));
        assert(randomBound == 60);
        assert(playback.animation.animationId == 10 + index / 2);
        assert(state.customStats[0] == index / 2);
        assert(pauses.remainingDays[0] == 4 && pauses.remainingDays[3] == 0);
        applyPetBehaviorDailyChanges(config, state, pauses);
        assert(pauses.remainingDays[0] == 3);
        assert(applyPetBehaviorAction(config, 2, state, pauses, playback, deterministicRandom));
        assert(pauses.remainingDays[0] == 4);
    }
    randomValue = 60;
    assertRejected(config);
    randomValue = 0;
    for (uint8_t index = 1; index < 4; ++index)
        config.actionOutcomes[index].weight = 0;
    assertRejected(config);
}
#if APP_MAX_ACTION_OUTCOMES >= 224
struct StreamedEffects
{
    uint16_t first;
    uint16_t count;
    uint16_t failAt;
};
bool readMaximumEffect(void *context, uint16_t index, PetBehaviorActionEffectConfig &effect)
{
    auto &reads = *static_cast<StreamedEffects *>(context);
    assert(index == reads.first + reads.count++);
    if (index == reads.failAt) return false;
    effect = {static_cast<uint8_t>(index % kPetBehaviorSlotCount), Operation::Set,
              static_cast<int64_t>(index / kPetBehaviorSlotCount + 1)};
    return true;
}
void testMaximumStreamedLottery()
{
    PetBehaviorConfig config = {};
    for (uint8_t slot = 0; slot < kPetBehaviorSlotCount; ++slot)
        config.stats[slot] = {true, 10, 0, 1000, 0};
    config.statCount = kPetBehaviorSlotCount;
    config.actionCount = 8;
    config.actionOutcomeCount = 224;
    config.actionEffectCount = 224 * kPetBehaviorSlotCount;
    config.actionEffectsStreamed = true;
    for (uint8_t slot = 0; slot < 8; ++slot)
    {
        auto &action = config.actions[slot];
        action.active = true;
        action.mode = PetBehaviorActionMode::RandomOutcome;
        action.firstOutcome = slot * 28;
        action.outcomeCount = 28;
        action.suspendDailyChangeDays = 7;
        for (uint8_t option = 0; option < 28; ++option)
        {
            const uint8_t row = slot * 28 + option;
            auto &outcome = config.actionOutcomes[row];
            outcome.weight = option + 1;
            outcome.animationPlayback = {{1, 1, static_cast<uint16_t>(slot + 1)}, 5,
                                         static_cast<uint16_t>(option + 1)};
            outcome.firstEffect = row * kPetBehaviorSlotCount;
            outcome.effectCount = kPetBehaviorSlotCount;
        }
    }
    for (uint8_t slot = 0; slot < 8; ++slot)
    for (uint8_t option = 0; option < 28; ++option)
    for (uint8_t edge = 0; edge < 2; ++edge)
    {
        randomValue = option * (option + 1) / 2 + (edge ? option : 0);
        PetStatSnapshot state = {};
        initializePetBehaviorStats(config, state);
        PetBehaviorDailyChangePauses pauses = {};
        PetBehaviorActionPlayback playback = {};
        const uint16_t row = slot * 28 + option;
        StreamedEffects reads = {static_cast<uint16_t>(row * kPetBehaviorSlotCount), 0, UINT16_MAX};
        assert(applyPetBehaviorAction(config, slot, state, pauses, playback, deterministicRandom,
                                      readMaximumEffect, &reads));
        assert(randomBound == 406 && reads.count == kPetBehaviorSlotCount);
        assert(playback.animation.animationId == slot + 1 && playback.versionSelection == option + 1);
        for (uint8_t stat = 0; stat < kPetBehaviorSlotCount; ++stat)
            assert(state.customStats[stat] == static_cast<uint32_t>(row + 1) && pauses.remainingDays[stat] == 7);
        const auto before = state;
        const auto beforePauses = pauses;
        reads.count = 0;
        reads.failAt = reads.first + kPetBehaviorSlotCount - 1;
        assert(!applyPetBehaviorAction(config, slot, state, pauses, playback, deterministicRandom,
                                       readMaximumEffect, &reads));
        assert(memcmp(&before, &state, sizeof(state)) == 0);
        assert(memcmp(&beforePauses, &pauses, sizeof(pauses)) == 0);
    }
}
#endif
} // namespace

int main()
{
    // Full uint32 values, signed changes, saturation and predicate crossings.
    auto wide = behaviorConfig();
    wide.stats[0] = {true, UINT32_MAX - 1U, 0, UINT32_MAX, 1};
    PetStatSnapshot values = {};
    PetBehaviorDailyChangePauses pauses = {};
    initializePetBehaviorStats(wide, values);
    assert(petBehaviorRangeChangeDays(wide, values, pauses,
        {runtimeValueIdForPetStat(0), UINT32_MAX, UINT32_MAX}, 100) == 1);
    applyPetBehaviorDailyChanges(wide, values, pauses, UINT32_MAX);
    assert(values.customStats[0] == UINT32_MAX);
    wide.stats[0].dailyChange = -static_cast<int64_t>(UINT32_MAX);
    applyPetBehaviorDailyChanges(wide, values, pauses, UINT32_MAX);
    assert(values.customStats[0] == 0);
    wide.actionEffects[0] = {0, Operation::Set, UINT32_MAX};
    wide.actionEffectCount = wide.actionOutcomes[0].effectCount = 1;
    PetBehaviorActionPlayback playback = {};
    assert(applyPetBehaviorAction(wide, 2, values, pauses, playback));
    assert(values.customStats[0] == UINT32_MAX);
    RuntimeValueContext context = {};
    context.petStats = values.customStats;
    context.activePetStatMask = 1;
    assert(matchesRuntimeRange({runtimeValueIdForPetStat(0), UINT32_MAX, UINT32_MAX}, context));
    wide.actionEffects[0] = {0, Operation::Change, 1};
    assert(applyPetBehaviorAction(wide, 2, values, pauses, playback));
    assert(values.customStats[0] == UINT32_MAX);
    wide.actionEffects[0].value = -static_cast<int64_t>(UINT32_MAX);
    assert(applyPetBehaviorAction(wide, 2, values, pauses, playback));
    assert(values.customStats[0] == 0);
    testDailyChangesAndSparseStats();
    testBatchDailyChangesAndBoundaries();
    testWideStatBinsAndCrossings();
    testAnimationOnlyAndOwnedEffects();
    testRejectedEffectsAreAtomic();
    testConditionalUsesOwnedRangePriorityAndPreEffectValues();
    testWeightedOutcomeBoundariesAndEffects();
#if APP_MAX_ACTION_OUTCOMES >= 224
    testMaximumStreamedLottery();
#endif
    return 0;
}
