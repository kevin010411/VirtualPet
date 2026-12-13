#include "common/AppProfile.h"
#if ENABLE_INSTRUCTION_RESPONSE
#include "game/InstructionRuntimeSettings.h"
#endif
#include "pet/PetBehaviorRuntimeRules.h"

#include "pet/PetBehaviorStatSlot.h"
#include "pet/Pet.h"

namespace
{
uint32_t clampedChange(uint32_t current, int64_t delta, uint32_t minimum, uint32_t maximum)
{
    const int64_t next = static_cast<int64_t>(current) + static_cast<int64_t>(delta);
    if (next < minimum)
        return minimum;
    if (next > maximum)
        return maximum;
    return static_cast<uint32_t>(next);
}

bool applyEffect(const PetBehaviorConfig &config,
                 uint8_t statSlot,
                 PetBehaviorEffectOperation operation,
                 int64_t value,
                 PetStatSnapshot &state,
                 bool *affectedSlots)
{
    const uint8_t mark = statSlot == kStageDaysEffectSlot ? kPetBehaviorSlotCount : statSlot;
    if (statSlot != kStageDaysEffectSlot && (statSlot >= kPetBehaviorSlotCount || !config.stats[statSlot].active))
        return false;
    if (affectedSlots[mark]) return false;
    affectedSlots[mark] = true;
    applyPetBehaviorEffect(config, state, {statSlot, operation, value});
    return true;
}

// Check both published counts and compiled storage before dereferencing a range.
bool validRange(uint16_t first, uint8_t count, uint16_t total, uint16_t capacity)
{
    return total <= capacity && static_cast<uint16_t>(first) + count <= total;
}

const PetBehaviorActionOutcomeConfig *selectOutcome(
    const PetBehaviorConfig &config, const PetBehaviorActionConfig &action,
    PetBehaviorRandomBoundedSource randomSource)
{
    if (!validRange(action.firstOutcome, action.outcomeCount,
                    config.actionOutcomeCount, kMaxPetBehaviorActionOutcomes))
        return nullptr;
    const auto *outcomes = config.actionOutcomes + action.firstOutcome;
    if (action.mode != PetBehaviorActionMode::RandomOutcome)
        return action.outcomeCount == 1 ? outcomes : nullptr;
    if (action.outcomeCount < kMinPetBehaviorRandomOutcomesPerAction ||
        action.outcomeCount > kMaxPetBehaviorLotteryOutcomesPerAction || randomSource == nullptr)
        return nullptr;

    uint16_t totalWeight = 0;
    for (uint8_t index = 0; index < action.outcomeCount; ++index)
        totalWeight += outcomes[index].weight;
    if (totalWeight == 0)
        return nullptr;
    const uint16_t selectedWeight = randomSource(totalWeight);
    if (selectedWeight >= totalWeight)
        return nullptr;
    uint16_t coveredWeight = 0;
    for (uint8_t index = 0; index < action.outcomeCount; ++index)
    {
        coveredWeight += outcomes[index].weight;
        if (selectedWeight < coveredWeight)
            return &outcomes[index];
    }
    return nullptr;
}

bool selectPlayback(const PetBehaviorConfig &config,
                    const PetBehaviorActionConfig &action,
                    const PetBehaviorActionOutcomeConfig &outcome,
                    const PetStatSnapshot &state,
                    PetBehaviorActionPlayback &playback)
{
    if (action.mode == PetBehaviorActionMode::Standard ||
        action.mode == PetBehaviorActionMode::RandomOutcome)
    {
        playback = outcome.animationPlayback;
        return true;
    }
    if (action.mode != PetBehaviorActionMode::ConditionalAnimation ||
        action.conditionCount > kMaxPetBehaviorActionConditionsPerAction ||
        !validRange(action.firstCondition, action.conditionCount,
                    config.actionConditionCount, kMaxPetBehaviorActionConditions))
        return false;

    const auto context = makeRuntimeValueContext(state.customStats,
        activePetBehaviorStatMask(config), state.stage_days, state.speciesSlot);
    const PetBehaviorActionConditionConfig *selected = nullptr;
    for (uint8_t index = 0; index < action.conditionCount; ++index)
    {
        const auto &condition = config.actionConditions[action.firstCondition + index];
        if (matchesRuntimeRange(condition.predicate, context) &&
            (selected == nullptr || condition.priority < selected->priority))
            selected = &condition;
    }
    if (selected != nullptr)
    {
        playback = selected->animationPlayback;
        return true;
    }
    playback = action.hasFallbackAnimation ? outcome.animationPlayback : PetBehaviorActionPlayback{};
    return true;
}

bool applyOutcomeEffects(const PetBehaviorConfig &config,
                         const PetBehaviorActionOutcomeConfig &outcome,
                         PetStatSnapshot &state, bool *affectedSlots,
                         PetBehaviorEffectReader reader, void *context)
{
    if (outcome.effectCount > kPetBehaviorSlotCount ||
        !validRange(outcome.firstEffect, outcome.effectCount,
                    config.actionEffectCount, kMaxPetBehaviorActionEffects))
        return false;
    for (uint8_t index = 0; index < outcome.effectCount; ++index)
    {
        PetBehaviorActionEffectConfig effect = {};
        const uint16_t row = outcome.firstEffect + index;
        if (config.actionEffectsStreamed)
        {
            if (reader == nullptr || !reader(context, row, effect)) return false;
        }
        else
        {
            if (row >= kStoredPetBehaviorActionEffects) return false;
            effect = config.actionEffects[row];
        }
        if (!applyEffect(config, effect.statSlot, effect.operation, effect.value, state, affectedSlots))
            return false;
    }
    return true;
}
} // namespace

uint32_t applyStageDaysEffect(uint32_t current, PetBehaviorEffectOperation operation, int64_t value)
{
    return clampedChange(operation == PetBehaviorEffectOperation::Set ? 0 : current,
                         value, 0, Pet::kStageDaysMax);
}

void applyPetBehaviorEffect(const PetBehaviorConfig &config, PetStatSnapshot &state,
                            const PetBehaviorActionEffectConfig &effect)
{
    if (effect.statSlot == kStageDaysEffectSlot)
        state.stage_days = applyStageDaysEffect(state.stage_days, effect.operation, effect.value);
    else
    {
        const auto &stat = config.stats[effect.statSlot];
        uint32_t &value = state.customStats[effect.statSlot];
        value = clampedChange(effect.operation == PetBehaviorEffectOperation::Set ? 0 : value,
                              effect.value, stat.minValue, stat.maxValue);
    }
}

void initializePetBehaviorStats(const PetBehaviorConfig &config, PetStatSnapshot &state)
{
    for (uint8_t slot = 0; slot < kPetBehaviorSlotCount; ++slot)
    {
        if (config.stats[slot].active)
            state.customStats[slot] = config.stats[slot].initialValue;
    }
}

void applyPetBehaviorDailyChanges(const PetBehaviorConfig &config,
                                  PetStatSnapshot &state,
                                  PetBehaviorDailyChangePauses &pauses, uint32_t days)
{
    for (uint8_t slot = 0; slot < kPetBehaviorSlotCount; ++slot)
    {
        const PetBehaviorStatConfig &stat = config.stats[slot];
        if (!stat.active)
            continue;
        const uint32_t paused = days < pauses.remainingDays[slot] ? days : pauses.remainingDays[slot];
        pauses.remainingDays[slot] -= paused;
        uint32_t activeDays = days - paused;
        const int64_t delta = stat.dailyChange;
        if (delta == 0 || activeDays == 0) continue;
        const int64_t value = state.customStats[slot];
        const int64_t gap = delta > 0 ? stat.maxValue - value : value - stat.minValue;
        const uint32_t magnitude = delta > 0 ? delta : -delta;
        const int64_t untilClamp = (gap + magnitude - 1) / magnitude;
        if (activeDays > untilClamp) activeDays = untilClamp;
        const int64_t next = value + delta * static_cast<int64_t>(activeDays);
        state.customStats[slot] = next < stat.minValue ? stat.minValue :
                            next > stat.maxValue ? stat.maxValue : static_cast<uint32_t>(next);
    }
}

uint32_t petBehaviorRangeChangeDays(const PetBehaviorConfig &config,
                                   const PetStatSnapshot &state,
                                   const PetBehaviorDailyChangePauses &pauses,
                                   const RuntimeRangePredicate &predicate, uint32_t limit)
{
    int64_t value, delta, low, high;
    if (predicate.valueId == kRuntimeValueStageDays)
    {
        value = state.stage_days;
        delta = 1;
        low = 0;
        high = Pet::kStageDaysMax;
    }
    else if (isRuntimeValueIdPetStat(predicate.valueId))
    {
        const uint8_t slot = runtimePetStatSlot(predicate.valueId);
        if (slot >= kPetBehaviorSlotCount || !config.stats[slot].active || pauses.remainingDays[slot])
            return limit;
        const auto &stat = config.stats[slot];
        value = state.customStats[slot];
        delta = stat.dailyChange;
        low = stat.minValue;
        high = stat.maxValue;
    }
    else return limit; // Species, Outfit and action counts do not drift with time.

    if (delta == 0 || predicate.minimum > high || predicate.maximum < low) return limit;
    const int64_t minimum = predicate.minimum < low ? low : predicate.minimum;
    const int64_t maximum = predicate.maximum > high ? high : predicate.maximum;
    int64_t days;
    if (delta > 0)
    {
        if (value < minimum) days = (minimum - value + delta - 1) / delta;
        else if (value <= maximum && maximum < high) days = (maximum - value) / delta + 1;
        else return limit;
    }
    else
    {
        const int64_t magnitude = -delta;
        if (value > maximum) days = (value - maximum + magnitude - 1) / magnitude;
        else if (value >= minimum && minimum > low) days = (value - minimum) / magnitude + 1;
        else return limit;
    }
    return days < limit ? days : limit;
}

uint32_t petBehaviorCatchUpDays(const PetBehaviorConfig &config,
                              const PetStatSnapshot &state,
                              const PetBehaviorDailyChangePauses &pauses, uint32_t limit)
{
    for (uint8_t slot = 0; slot < kPetBehaviorSlotCount; ++slot)
    {
        if (!config.stats[slot].active) continue;
        const uint32_t paused = pauses.remainingDays[slot];
        if (paused && paused < limit) limit = paused;
#if ENABLE_DEATH
        if (config.deathEnabled && (config.deathStatMask & (1U << slot)))
            limit = petBehaviorRangeChangeDays(config, state, pauses,
                {runtimeValueIdForPetStat(slot), INT32_MIN, 0}, limit);
#endif
    }
    for (uint8_t index = 0; index < config.petStateCount; ++index)
        limit = petBehaviorRangeChangeDays(config, state, pauses, config.petStates[index].predicate, limit);
    return limit;
}

bool applyPetBehaviorAction(const PetBehaviorConfig &config,
                            uint8_t actionSlot,
                            PetStatSnapshot &state,
                            PetBehaviorDailyChangePauses &pauses,
                            PetBehaviorActionPlayback &playback,
                            PetBehaviorRandomBoundedSource randomSource,
                            PetBehaviorEffectReader effectReader, void *effectContext,
                            uint8_t *selectedOutcome)
{
    playback = {};
    if (actionSlot >= kMaxPetBehaviorActions || !config.actions[actionSlot].active)
        return false;

    const PetBehaviorActionConfig &action = config.actions[actionSlot];
    const auto *outcome = selectOutcome(config, action, randomSource);
    if (outcome == nullptr || !selectPlayback(config, action, *outcome, state, playback))
        return false;

    // Resolve conditions against the original values, then apply the selected
    // Outcome to a temporary state. Publish values and pauses only on success.
    PetStatSnapshot next = state;
    bool affectedSlots[kPetBehaviorSlotCount + 1] = {};
    if (!applyOutcomeEffects(config, *outcome, next, affectedSlots, effectReader, effectContext))
        return false;

    for (uint8_t slot = 0; slot < kPetBehaviorSlotCount; ++slot)
    {
        if (affectedSlots[slot] &&
            pauses.remainingDays[slot] < action.suspendDailyChangeDays)
        {
            pauses.remainingDays[slot] = action.suspendDailyChangeDays;
        }
    }
    state = next;
    if (selectedOutcome != nullptr)
        *selectedOutcome = static_cast<uint8_t>(outcome - config.actionOutcomes);
    return true;
}

#if ENABLE_GUESS_GAME || ENABLE_LEGACY_INSTRUCTION_RESPONSE
static bool applyEffectGroup(const PetBehaviorConfig &config, const GroupedPetEffect *effects,
                             uint8_t count, uint8_t group, PetStatSnapshot &next)
{
    bool affectedSlots[kPetBehaviorSlotCount + 1] = {};
    for (uint8_t index = 0; index < count; ++index)
    {
        const auto &effect = effects[index];
        if (effect.group == group &&
            !applyEffect(config, effect.statSlot, effect.operation, effect.value, next, affectedSlots))
            return false;
    }
    return true;
}
#endif

#if ENABLE_GUESS_GAME
bool applyPetBehaviorGuessOutcome(const PetBehaviorConfig &config, PetBehaviorGuessOutcome outcome,
                                  PetStatSnapshot &state)
{
    auto next = state;
    if (!applyEffectGroup(config, config.guessEffects, config.guessEffectCount,
                          static_cast<uint8_t>(outcome), next)) return false;
    state = next;
    return true;
}
#endif

#if ENABLE_INSTRUCTION_RESPONSE
bool applyPetBehaviorInstructionResults(const PetBehaviorConfig &config,
                                        const InstructionRuntimeSettings &settings,
                                        uint32_t correctMask, uint8_t count, TrainingMode trainingMode,
                                        PetStatSnapshot &state)
{
    PetStatSnapshot next = state;
#if ENABLE_TRAINING_COURSES
    if (trainingMode != TrainingMode::None)
    {
        const auto *course = settings.trainingCourse(trainingMode);
        if (course == nullptr) return false;
        const auto &training = course->settings;
        if (count != training.rounds) return false;
        uint8_t score = 0;
        for (uint8_t round = 0; round < count; ++round)
            if (correctMask & (1UL << round)) ++score;
        bool affectedSlots[kPetBehaviorSlotCount + 1] = {};
        if (!applyEffect(config, training.scoreSlot, PetBehaviorEffectOperation::Set, score, next, affectedSlots) ||
            !applyEffect(config, training.completionSlot, PetBehaviorEffectOperation::Set, 1, next, affectedSlots))
            return false;
        state = next;
        return true;
    }
#else
    (void)trainingMode;
#endif
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    for (uint8_t round = 0; round < count; ++round)
    {
        const uint8_t group = (correctMask & (1UL << round)) ? 0 : 1;
        if (!applyEffectGroup(config, settings.instructionEffects, settings.instructionEffectCount,
                              group, next)) return false;
    }
    state = next;
    return true;
#else
    return false;
#endif
}
#endif

uint8_t PetBehaviorConfig::stateFor(const PetStatSnapshot &snapshot) const
{
#if ENABLE_EVENT_LINKS
    if (snapshot.journey.idle) return snapshot.journey.idle - 1;
#endif
    const auto context = makeRuntimeValueContext(snapshot.customStats, activePetBehaviorStatMask(*this),
                                                 snapshot.stage_days, snapshot.speciesSlot, snapshot.outfitSlot);
    for (uint8_t slot = 0; slot < petStateCount; ++slot)
        if (matchesRuntimeRange(petStates[slot].predicate, context)) return slot + 1;
    return 0;
}
