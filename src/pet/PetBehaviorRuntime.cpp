#include "pet/PetBehaviorRuntime.h"

#include "animation/AnimationController.h"
#include "animation/Animation.h"
#include "pet/Pet.h"
#include "pet/PetBehaviorRuntimeRules.h"
#include "resources/AssetResources.h"
#include "common/FirmwareRandom.h"
#include "appearance/AppearanceLoader.h"
#include "common/LittleEndian.h"
#include "common/SdBinaryRead.h"
#include "collection/CollectionGameEvent.h"

namespace
{
PlaybackResult resolveActionAnimation(const PetBehaviorActionPlayback &playback,
                                      AssetResources &resources,
                                      Animation &animation)
{
    if (!playback.animation.valid() || playback.playbackCount == 0)
        return PlaybackResult::PlaybackFailed;
    animation = Animation::complete(playback.animation, playback.playbackCount);
    if (playback.versionSelection != 0)
    {
        animation.versionIndex = playback.versionSelection - 1;
        return resources.frameCountFor(playback.animation, animation.versionIndex) != 0
            ? PlaybackResult::Accepted : PlaybackResult::AnimationMissing;
    }
    const uint16_t versionCount = resources.versionCountFor(playback.animation);
    if (versionCount == 0)
        return PlaybackResult::AnimationMissing;
    animation.versionIndex = versionCount == 1 ? 0 : static_cast<uint8_t>(FirmwareRandom::below(versionCount));
    return PlaybackResult::Accepted;
}
struct ActionEffectFile
{
    SdBaseFile file;
    SdFat *sd = nullptr;
    uint32_t offset = 0;
    bool opened = false;
    bool failed = false;
    ActionEffectFile() = default;
    ActionEffectFile(SdFat *card, uint32_t start) : sd(card), offset(start) {}
    ~ActionEffectFile() { file.close(); }
};

bool readActionEffect(void *context, uint16_t row, PetBehaviorActionEffectConfig &effect)
{
    auto &source = *static_cast<ActionEffectFile *>(context);
    PetBehaviorActionEffectConfig record;
    if (!source.opened)
    {
        if (source.sd == nullptr || !source.file.open("/runtime.bin", FILE_READ))
        { source.failed = true; return false; }
        source.opened = true;
    }
    if (!readSdAt(source.file, source.offset + static_cast<uint32_t>(row) * sizeof(record),
                  reinterpret_cast<uint8_t *>(&record), sizeof(record)))
    { source.failed = true; return false; }
    effect = record;
    return true;
}
} // namespace

PetBehaviorRuntime::PetBehaviorRuntime(const PetBehaviorConfig &configRef,
                                       Pet &petRef,
                                       AnimationController &animationsRef,
                                       AssetResources &resourcesRef
#if ENABLE_COLLECTION_GAME_EVENTS
                                       , const RuntimeTableConfig &collectionSource
#endif
                                       )
    : config(configRef),
      pet(petRef),
      animations(animationsRef),
      resources(resourcesRef),
      dailyChangePauses{}
#if ENABLE_COLLECTION_GAME_EVENTS
      , collectionSource(collectionSource)
#endif
{
}

bool PetBehaviorRuntime::hasAction(uint8_t actionSlot) const
{
    return actionSlot < kMaxPetBehaviorActions && config.actions[actionSlot].active;
}

void PetBehaviorRuntime::initializeStats()
{
    resetTransientState();
    PetStatSnapshot state = pet.statSnapshot();
    initializePetBehaviorStats(config, state);
    pet.commitStatSnapshot(state, kPetBehaviorSlotCount);
}

bool PetBehaviorRuntime::catchUpDays(AppearanceLoader &loader, uint32_t limit, uint32_t &days) const
{
    return loader.catchUpDays(config, pet.statSnapshot(), dailyChangePauses, limit, days);
}

bool PetBehaviorRuntime::applyDayChanges(PetStatSnapshot &state, PetBehaviorDailyChangePauses &pauses,
                                         uint32_t days) const
{
    applyPetBehaviorDailyChanges(config, state, pauses, days);
    state.stage_days = applyStageDaysEffect(state.stage_days, PetBehaviorEffectOperation::Change, days);
    for (uint8_t i = 0; i < config.dayResetCount; ++i)
    {
        const auto &effect = config.dayResets[i];
        if (effect.statSlot == kStageDaysEffectSlot)
            state.stage_days = applyStageDaysEffect(state.stage_days, effect.operation, effect.value);
        else if (effect.statSlot < config.statCount)
            state.customStats[effect.statSlot] = static_cast<uint32_t>(
                effect.value > config.stats[effect.statSlot].maxValue ? config.stats[effect.statSlot].maxValue : effect.value);
        else return false;
    }
    return true;
}

bool PetBehaviorRuntime::advancePetDay(uint32_t days)
{
    const PersistedPetState before = pet.persistentState();
    PetStatSnapshot state = pet.statSnapshot();
    PetBehaviorDailyChangePauses nextPauses = dailyChangePauses;
    if (!applyDayChanges(state, nextPauses, days) ||
        commitValues(state, UINT8_MAX, before, days != 0) != PetBehaviorActionResult::Applied)
        return false;
    dailyChangePauses = nextPauses;
    return true;
}

PetBehaviorActionResult PetBehaviorRuntime::executeAction(uint8_t actionSlot)
{
    if (pet.isDead() || pet.pendingActionOutcome() != UINT8_MAX || !hasAction(actionSlot))
        return PetBehaviorActionResult::Rejected;

    PetStatSnapshot state = pet.statSnapshot();
    if (config.actionGateCount)
    {
        ActionEffectFile gateSource;
        SdBaseFile &file = gateSource.file;
        if (!file.open("/runtime.bin", FILE_READ) || !file.seekSet(config.actionGatesOffset))
            return PetBehaviorActionResult::ResourceReadFailed;
        for (uint16_t i = 0; i < config.actionGateCount; ++i)
        {
            uint8_t record[12];
            if (file.read(record, sizeof(record)) != sizeof(record))
                return PetBehaviorActionResult::ResourceReadFailed;
            if (record[0] != actionSlot) continue;
            const uint32_t left =
#if ENABLE_EVENT_LINKS
                record[1] == 253 ? state.speciesSlot * 256U + state.outfitSlot :
                record[1] == 254 ? state.speciesSlot :
#endif
                record[1] == 255 ? state.stage_days : state.customStats[record[1]];
            uint32_t right = LittleEndian::readU32(record + 4);
            if (record[3]) right = right == 255 ? state.stage_days : state.customStats[right];
            const bool accepted = record[2] == 0 ? left < right : record[2] == 1 ? left <= right :
                record[2] == 2 ? left == right : record[2] == 3 ? left >= right : left > right;
            if (!accepted)
            {
#if ENABLE_EVENT_LINKS
                file.close();
                if (usesStatEvents() && !settleStatMutation(saveContext, {state, static_cast<uint8_t>(actionSlot + 128), false}))
                    return PetBehaviorActionResult::ResourceReadFailed;
#endif
                return PetBehaviorActionResult::Rejected;
            }
        }
        file.close();
    }
    const PersistedPetState before = pet.persistentState();
    PetBehaviorDailyChangePauses nextPauses = dailyChangePauses;
    PetBehaviorActionPlayback playback = {};
    uint8_t selectedOutcome = UINT8_MAX;
    ActionEffectFile effectSource(resources.sdCard(), config.actionEffectsOffset);
    if (!applyPetBehaviorAction(
            config, actionSlot, state, nextPauses, playback, FirmwareRandom::below,
            readActionEffect, &effectSource, &selectedOutcome))
        return effectSource.failed ? PetBehaviorActionResult::ResourceReadFailed : PetBehaviorActionResult::Rejected;
    const auto &action = config.actions[actionSlot];
    const bool evolvesAfterPlayback = playback.evolutionSpecies || action.evolutionAfterPlayback;
    if (action.effectsAfterPlayback || evolvesAfterPlayback)
        pet.setPendingActionOutcome(selectedOutcome);
    if (action.effectsAfterPlayback)
    {
        if (saveMutation != nullptr && !saveMutation(saveContext, false))
        {
            pet.restoreState(before);
            return PetBehaviorActionResult::ResourceReadFailed;
        }
        startPendingPlayback(action, playback);
        return PetBehaviorActionResult::AwaitingCompletion;
    }

    const auto committed = commitValues(state, actionSlot, before);
    if (committed != PetBehaviorActionResult::Applied) return committed;
    dailyChangePauses = nextPauses;
    if (pet.isDead()) return PetBehaviorActionResult::Applied;

    const PlaybackResult result = playAction(action, playback);
    pendingPlaybackStarted = evolvesAfterPlayback && result == PlaybackResult::Accepted;
    return result == PlaybackResult::AnimationMissing
           ? PetBehaviorActionResult::AppliedAnimationMissing : PetBehaviorActionResult::Applied;
}

PetBehaviorActionResult PetBehaviorRuntime::commitValues(
    PetStatSnapshot &state, uint8_t actionSlot, const PersistedPetState &before, bool advanceDay,
    PetBehaviorDailyChangePauses *pendingDay)
{
    const bool isAction = actionSlot != UINT8_MAX;
#if ENABLE_STAT_EVENTS
    if (usesStatEvents())
    {
        if (settleStatMutation(saveContext, {state, actionSlot, advanceDay, pendingDay})) return PetBehaviorActionResult::Applied;
        if (isAction) pet.restoreState(before);
        return PetBehaviorActionResult::ResourceReadFailed;
    }
#else
    (void)advanceDay;
#endif
    if (pendingDay && !applyDayChanges(state, *pendingDay, 1))
    {
        pet.restoreState(before);
        return PetBehaviorActionResult::ResourceReadFailed;
    }
    if (!pet.commitStatSnapshot(state, kPetBehaviorSlotCount))
    {
        if (isAction) pet.restoreState(before);
        return PetBehaviorActionResult::Rejected;
    }
#if ENABLE_COLLECTION_CATALOG
    if (isAction)
        for (uint8_t index = 0; index < config.trackedActionCount; ++index)
            if (config.trackedActions[index] == actionSlot) { pet.incrementActionCount(index); break; }
#endif
#if ENABLE_COLLECTION_GAME_EVENTS
    const bool recorded = recordCollectionGameEvent(resources.sdCard(), collectionSource, pet, before,
                                                   CollectionGameEvent::StatTransition);
#else
    constexpr bool recorded = true;
#endif
    const bool needsSave = saveMutation && (isAction || config.manualDays);
    if (recorded && (!needsSave || saveMutation(saveContext, isAction)))
        return PetBehaviorActionResult::Applied;
    pet.restoreState(before);
    return PetBehaviorActionResult::ResourceReadFailed;
}

PlaybackResult PetBehaviorRuntime::playAction(const PetBehaviorActionConfig &action,
                                             const PetBehaviorActionPlayback &playback)
{
    Animation sequence[2 + kMaxPetBehaviorFollowingAnimationsPerAction];
    uint8_t count = 0;
    if (action.followingAnimationCount > kMaxPetBehaviorFollowingAnimationsPerAction ||
        static_cast<uint16_t>(action.firstFollowingAnimation) + action.followingAnimationCount >
            kMaxPetBehaviorFollowingAnimations)
        return PlaybackResult::PlaybackFailed;
    if (action.prelude.animation.valid())
    {
        const PlaybackResult result = resolveActionAnimation(action.prelude, resources, sequence[count]);
        if (result != PlaybackResult::Accepted) return result;
        ++count;
    }
    for (uint8_t index = 0; index <= action.followingAnimationCount; ++index)
    {
        const auto &segment = index == 0 ? playback :
            config.followingAnimations[action.firstFollowingAnimation + index - 1];
        if (index == 0 && !segment.animation.valid())
            continue;
        const PlaybackResult buildResult = resolveActionAnimation(segment, resources, sequence[count]);
        if (buildResult != PlaybackResult::Accepted)
            return buildResult;
        ++count;
    }

    if (count == 0)
        return PlaybackResult::Accepted;

    AnimationSequence request(sequence, count);
    return animations.replace(request);
}

PendingActionProgress PetBehaviorRuntime::startPendingPlayback(
    const PetBehaviorActionConfig &action, const PetBehaviorActionPlayback &playback)
{
    pendingPlaybackStarted = playAction(action, playback) == PlaybackResult::Accepted;
    return pendingPlaybackStarted ? PendingActionProgress::Playing : PendingActionProgress::Failed;
}

PendingActionProgress PetBehaviorRuntime::continuePendingAction(uint8_t &species, uint8_t &outfit)
{
    const uint8_t index = pet.pendingActionOutcome();
    for (uint8_t slot = 0; slot < config.actionCount; ++slot)
    {
        const auto &action = config.actions[slot];
        if (index < action.firstOutcome || index >= action.firstOutcome + action.outcomeCount)
            continue;
        const auto &playback = config.actionOutcomes[index].animationPlayback;
        if (!playback.evolutionSpecies && !action.effectsAfterPlayback && !action.evolutionAfterPlayback)
            break;
        if (pendingPlaybackStarted && animations.hasFinitePlayback())
            return PendingActionProgress::Playing;
        if (action.effectsAfterPlayback)
        {
            const PersistedPetState before = pet.persistentState();
            auto state = pet.statSnapshot();
            auto nextPauses = dailyChangePauses;
            PetBehaviorActionPlayback selected = {};
            ActionEffectFile effectSource(resources.sdCard(), config.actionEffectsOffset);
            if (!applyPetBehaviorAction(config, slot, state, nextPauses, selected, nullptr, readActionEffect, &effectSource))
                return PendingActionProgress::Failed;
            if (!pendingPlaybackStarted) return startPendingPlayback(action, selected);
            const bool advanceDay = action.advanceDayAfterPlayback;
            pendingPlaybackStarted = false;
            pet.setPendingActionOutcome(UINT8_MAX);
            if (commitValues(state, slot, before, advanceDay, advanceDay ? &nextPauses : nullptr) != PetBehaviorActionResult::Applied)
                return PendingActionProgress::Failed;
            dailyChangePauses = nextPauses;
            return advanceDay ? PendingActionProgress::DayAdvanced : PendingActionProgress::Settled;
        }
        if (!pendingPlaybackStarted) return startPendingPlayback(action, playback);
        pendingPlaybackStarted = false;
        if (action.evolutionAfterPlayback)
            return PendingActionProgress::CheckEvolution;
        species = playback.evolutionSpecies;
        outfit = playback.evolutionOutfit;
        return PendingActionProgress::Evolve;
    }
    return PendingActionProgress::Failed;
}

#if ENABLE_GUESS_GAME
bool PetBehaviorRuntime::applyGuessOutcome(PetBehaviorGuessOutcome outcome)
{
    if (pet.isDead()) return false;
    PetStatSnapshot state = pet.statSnapshot();
    if (!applyPetBehaviorGuessOutcome(config, outcome, state))
        return false;
#if ENABLE_STAT_EVENTS
    if (usesStatEvents()) return settleStatMutation(saveContext, {state, UINT8_MAX, false});
#endif
    return pet.commitStatSnapshot(state, kPetBehaviorSlotCount);
}
#endif

AssetData::AnimationRef PetBehaviorRuntime::baseAnimation() const
{
#if ENABLE_DEATH
    if (pet.isDead()) return config.deathAnimation.valid() ? config.deathAnimation : config.idleAnimation;
#else
    if (pet.isDead()) return config.idleAnimation;
#endif
    return config.idleForState(config.stateFor(pet.statSnapshot()));
}

bool PetBehaviorRuntime::isDead() const { return pet.isDead(); }

#if ENABLE_INSTRUCTION_RESPONSE
bool PetBehaviorRuntime::applyInstructionResults(const InstructionRuntimeSettings &settings, uint32_t correctMask, uint8_t count, TrainingMode trainingMode)
{
    if (pet.isDead()) return false;
    PetStatSnapshot state = pet.statSnapshot();
    if (!applyPetBehaviorInstructionResults(config, settings, correctMask, count, trainingMode, state)) return false;
#if ENABLE_STAT_EVENTS
    if (usesStatEvents()) return settleStatMutation(saveContext, {state, UINT8_MAX, false});
#endif
    return pet.commitStatSnapshot(state, kPetBehaviorSlotCount);
}
#endif

#if ENABLE_STAT_EVENTS
namespace
{
bool wouldDie(const PetBehaviorConfig &config, const PetStatSnapshot &values)
{
#if ENABLE_DEATH
    if (config.deathEnabled)
        for (uint8_t slot = 0; slot < kPetCustomStatCount; ++slot)
            if ((config.deathStatMask & (1U << slot)) && values.customStats[slot] == 0) return true;
#else
    (void)config;
    (void)values;
#endif
    return false;
}
}


bool PetBehaviorRuntime::resolveEvents(const StatEventSettings &settings, const PetStatSnapshot &before,
                                       const StatMutation &mutation, uint8_t option, PetStatEventResult &events) const
{
    const uint8_t action = mutation.actionSlot;
    events.values = mutation.values;
#if ENABLE_EVENT_LINKS
    // Match the editor: action effects, completion branch, daily changes and reset, triggers.
    if (settings.linkCount && action < kDeniedAction && !wouldDie(config, events.values) &&
        !applyActionBranch(resources.sdCard(), settings, config, action, events)) return false;
    const bool skip = events.branchTerminal || (action >= kDeniedAction && action != UINT8_MAX);
#else
    (void)option;
    constexpr bool skip = false;
#endif
    if (mutation.pendingDay && !applyDayChanges(events.values, *mutation.pendingDay, 1)) return false;
    const auto settled = events.values;
    if (!skip && !(action != UINT8_MAX && wouldDie(config, settled)) &&
        !settleStatEvents(resources.sdCard(), settings, config, before, settled, events))
    {
        resources.recordAssetDataErrorResource("runtime.bin");
        return false;
    }
#if ENABLE_EVENT_LINKS
    if (settings.linkCount && !events.terminal && !wouldDie(config, events.values))
        return settleEventLinks(resources.sdCard(), settings, config, before, events, action, mutation.daily, option);
#endif
    return true;
}
#endif
