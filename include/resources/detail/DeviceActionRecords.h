#pragma once

#include <stddef.h>
#include <type_traits>
#include "pet/PetBehaviorTypes.h"

// Runtime Table v43 stores explicit little-endian records. SD reads copy bytes into
// aligned destination arrays. Fail the build if a target changes the agreed layout.
#if !defined(__BYTE_ORDER__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "Device action records require little-endian integers."
#endif
namespace DeviceActionRecords
{
using Action = PetBehaviorActionConfig;
using Outcome = PetBehaviorActionOutcomeConfig;
using Condition = PetBehaviorActionConditionConfig;
using Effect = PetBehaviorActionEffectConfig;
using Stat = PetBehaviorStatConfig;
using Playback = PetBehaviorAnimationPlaybackConfig;
using Ref = AssetData::AnimationRef;
template<typename T, size_t Size>
constexpr bool record = sizeof(T) == Size && std::is_standard_layout<T>::value && std::is_trivially_copyable<T>::value;

static_assert(record<Ref, 4> && offsetof(Ref, speciesSlot) == 0 && offsetof(Ref, outfitSlot) == 1 && offsetof(Ref, animationId) == 2);
static_assert(record<Playback, 8> && offsetof(Playback, animation) == 0 && offsetof(Playback, playbackCount) == 4 &&
    offsetof(Playback, versionSelection) == 5 && offsetof(Playback, evolutionSpecies) == 6 && offsetof(Playback, evolutionOutfit) == 7);
static_assert(record<Action, 22> && offsetof(Action, active) == 0 && offsetof(Action, mode) == 1 &&
    offsetof(Action, hasFallbackAnimation) == 2 && offsetof(Action, suspendDailyChangeDays) == 3 &&
    offsetof(Action, firstOutcome) == 4 && offsetof(Action, outcomeCount) == 5 &&
    offsetof(Action, firstCondition) == 6 && offsetof(Action, conditionCount) == 7 &&
    offsetof(Action, firstFollowingAnimation) == 8 && offsetof(Action, followingAnimationCount) == 9 &&
    offsetof(Action, prelude) == 10 && offsetof(Action, effectsAfterPlayback) == 18 &&
    offsetof(Action, advanceDayAfterPlayback) == 19 && offsetof(Action, evolutionAfterPlayback) == 20);
static_assert(record<Outcome, 12> && offsetof(Outcome, animationPlayback) == 0 && offsetof(Outcome, firstEffect) == 8 &&
    offsetof(Outcome, weight) == 10 && offsetof(Outcome, effectCount) == 11);
static_assert(record<RuntimeRangePredicate, 24> && offsetof(RuntimeRangePredicate, valueId) == 0 &&
    offsetof(RuntimeRangePredicate, minimum) == 8 && offsetof(RuntimeRangePredicate, maximum) == 16);
static_assert(record<Condition, 40> && offsetof(Condition, predicate) == 0 &&
    offsetof(Condition, animationPlayback) == 24 && offsetof(Condition, priority) == 32);
static_assert(record<Effect, 16> && offsetof(Effect, statSlot) == 0 && offsetof(Effect, operation) == 1 && offsetof(Effect, value) == 8);
static_assert(record<Stat, 24> && offsetof(Stat, active) == 0 && offsetof(Stat, initialValue) == 4 &&
    offsetof(Stat, minValue) == 8 && offsetof(Stat, maxValue) == 12 && offsetof(Stat, dailyChange) == 16);
} // namespace DeviceActionRecords
