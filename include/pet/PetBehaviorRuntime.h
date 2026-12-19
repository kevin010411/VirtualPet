#pragma once

#include <stdint.h>

#include "animation/Animation.h"
#include "pet/PetBehaviorRuntimeRules.h"
#if ENABLE_STAT_EVENTS
#include "pet/PetStatEvents.h"

struct StatMutation {
    const PetStatSnapshot &values;
    uint8_t actionSlot;
    bool daily;
    // Only an action that advances the day still has a pending day reset.
    PetBehaviorDailyChangePauses *pendingDay = nullptr;
};
#endif

class AnimationController;
class Pet;
class AssetResources;
class AppearanceLoader;
struct PetStatSnapshot;
struct PersistedPetState;
struct RuntimeTableConfig;

enum class PetBehaviorActionResult : uint8_t {
    Rejected,
    ResourceReadFailed,
    Applied,
    AppliedAnimationMissing,
    AwaitingCompletion,
};

enum class PendingActionProgress : uint8_t { Playing, Evolve, CheckEvolution, Settled, DayAdvanced, Failed };

class PetBehaviorRuntime {
public:
    PetBehaviorRuntime(const PetBehaviorConfig &config, Pet &pet, AnimationController &animations,
                       AssetResources &resources
#if ENABLE_COLLECTION_GAME_EVENTS
                       , const RuntimeTableConfig &collectionSource
#endif
                       );

#if ENABLE_COLLECTION_CATALOG
    void recordTrackedAction(uint8_t slot);
#endif
    bool hasAction(uint8_t actionSlot) const;
    // Settle derived unlocks only once the selected Action effects are applied.
    void setPersistence(bool (*save)(void *, bool settleActionEffects), void *context) { saveMutation = save; saveContext = context; }
#if ENABLE_STAT_EVENTS
    bool resolveEvents(const StatEventSettings &settings, const PetStatSnapshot &before,
                       const StatMutation &mutation, uint8_t option, PetStatEventResult &events) const;
    void setStatEventSettlement(bool (*settle)(void *, const StatMutation &)) {
        settleStatMutation = settle;
    }
#endif
    void initializeStats();
    void resetTransientState() { dailyChangePauses = {}; pendingPlaybackStarted = false; }
    void interruptPendingActionPlayback() { pendingPlaybackStarted = false; }
    bool isDead() const;
    bool advancePetDay(uint32_t days = 1);
    bool catchUpDays(AppearanceLoader &loader, uint32_t limit, uint32_t &days) const;
    PetBehaviorActionResult executeAction(uint8_t actionSlot);
    PendingActionProgress continuePendingAction(uint8_t &species, uint8_t &outfit);
#if ENABLE_GUESS_GAME
    bool applyGuessOutcome(PetBehaviorGuessOutcome outcome);
#endif
#if ENABLE_INSTRUCTION_RESPONSE
    bool applyInstructionResults(const InstructionRuntimeSettings &settings, uint32_t correctMask, uint8_t count, TrainingMode trainingMode);
#endif
    AssetData::AnimationRef baseAnimation() const;

private:
#if ENABLE_GUESS_GAME || ENABLE_INSTRUCTION_RESPONSE
    bool commitGameResult(const PetStatSnapshot &state);
#endif
    const PetBehaviorConfig &config;
    Pet &pet;
    AnimationController &animations;
    AssetResources &resources;
#if ENABLE_COLLECTION_GAME_EVENTS
    const RuntimeTableConfig &collectionSource;
#endif
    PetBehaviorDailyChangePauses dailyChangePauses;
    bool pendingPlaybackStarted = false;
    PlaybackResult playAction(const PetBehaviorActionConfig &action, const PetBehaviorActionPlayback &playback);
    PendingActionProgress startPendingPlayback(const PetBehaviorActionConfig &action, const PetBehaviorActionPlayback &playback);
    bool applyDayChanges(PetStatSnapshot &state, PetBehaviorDailyChangePauses &pauses, uint32_t days) const;
    PetBehaviorActionResult commitValues(PetStatSnapshot &state, uint8_t slot,
                                         const PersistedPetState &before, bool advanceDay = false,
                                         PetBehaviorDailyChangePauses *pendingDay = nullptr);
    bool (*saveMutation)(void *, bool settleActionEffects) = nullptr;
    void *saveContext = nullptr;
#if ENABLE_STAT_EVENTS
    bool (*settleStatMutation)(void *, const StatMutation &) = nullptr;
    bool usesStatEvents() const { return settleStatMutation != nullptr; }
#endif
};
