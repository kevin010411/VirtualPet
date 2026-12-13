#include "resources/detail/RuntimeTableDecoders.h"

#include <string.h>
#include "resources/detail/DeviceActionRecords.h"
#include "controller/SystemCommandCatalog.h"
#include "pet/RuntimeValueResolver.h"
#if ENABLE_COLLECTION_CATALOG
#include "collection/CollectionCatalog.h"
#endif

namespace RuntimeTableInternal
{
namespace
{
struct ScopedAnimations
{
    const Source &source;
    const Section &assets;
    const Section &animations;
    ActiveAssetScope scope;

    bool resolve(uint16_t reference, AssetData::AnimationRef &animation) const
    {
        // Global action rows include animations exported for other appearances.
        return resolveAnimation(source, assets, animations, reference, scope, animation) != AnimationResolution::Failed;
    }
};

#if ENABLE_GUESS_GAME || ENABLE_LEGACY_INSTRUCTION_RESPONSE
static_assert(sizeof(GroupedPetEffect) == 16 && offsetof(GroupedPetEffect, value) == 8);
template <size_t Capacity>
bool loadEffects(const RuntimeTable &table, SectionType type, uint8_t slots,
                 GroupedPetEffect (&effects)[Capacity], uint8_t &count)
{
    if (!readBank(table, type, effects, count)) return false;
    for (uint8_t i = 0; i < count; ++i)
        if (effects[i].statSlot != UINT8_MAX && effects[i].statSlot >= slots) return false;
    return true;
}
#endif

bool resolvePlayback(const ScopedAnimations &refs, PetBehaviorAnimationPlaybackConfig &playback)
{
    const uint16_t reference = playback.animation.animationId;
    if (reference != kNone16) return refs.resolve(reference, playback.animation);
    playback.animation = {};
    return true;
}

bool decodeActions(const RuntimeTable &table, const ScopedAnimations &refs, PetBehaviorConfig &config)
{
    uint8_t followingCount;
    if (!table.find(DeviceActions) || !table.find(DeviceOutcomes) ||
        !readBank(table, DeviceActions, config.actions, config.actionCount) ||
        !readBank(table, DeviceOutcomes, config.actionOutcomes, config.actionOutcomeCount) ||
        !readBank(table, DeviceActionConditions, config.actionConditions, config.actionConditionCount) ||
        !readBank(table, DeviceFollowing, config.followingAnimations, followingCount)) return false;

    const Section *effects = table.find(DeviceEffects);
    config.actionEffectCount = effects ? effects->count : 0;
    if (config.actionEffectCount > kMaxPetBehaviorActionEffects) return false;
    config.actionEffectsOffset = effects ? effects->offset : 0;
    config.actionEffectsStreamed = config.actionEffectCount > kStoredPetBehaviorActionEffects;
    if (!config.actionEffectsStreamed &&
        !readBank(table, DeviceEffects, config.actionEffects, config.actionEffectCount)) return false;

    for (uint8_t index = 0; index < config.actionCount; ++index)
    {
        auto &action = config.actions[index];
        if (action.firstOutcome + action.outcomeCount > config.actionOutcomeCount ||
            action.firstCondition + action.conditionCount > config.actionConditionCount ||
            action.firstFollowingAnimation + action.followingAnimationCount > followingCount ||
            action.outcomeCount > kMaxPetBehaviorLotteryOutcomesPerAction ||
            action.conditionCount > kMaxPetBehaviorActionConditionsPerAction ||
            action.followingAnimationCount > kMaxPetBehaviorFollowingAnimationsPerAction ||
            !resolvePlayback(refs, action.prelude)) return false;
    }
    for (uint8_t index = 0; index < config.actionOutcomeCount; ++index)
    {
        auto &outcome = config.actionOutcomes[index];
        if (uint32_t(outcome.firstEffect) + outcome.effectCount > config.actionEffectCount ||
            outcome.effectCount > kPetBehaviorSlotCount ||
            !resolvePlayback(refs, outcome.animationPlayback)) return false;
    }
    for (uint8_t index = 0; index < config.actionConditionCount; ++index)
        if (!resolvePlayback(refs, config.actionConditions[index].animationPlayback)) return false;
    for (uint8_t index = 0; index < followingCount; ++index)
        if (!resolvePlayback(refs, config.followingAnimations[index])) return false;
    return true;
}

bool indexIdleButtons(const RuntimeTable &table, ActiveAssetScope scope, uint32_t *offsets)
{
    const Section *rows = table.find(IdleButtons);
    if (rows == nullptr)
        return true;
    for (uint16_t index = 0; index < rows->count; ++index)
    {
        uint8_t row[20];
        if (!readRecord(table.source, *rows, index, row))
            return false;
        if (row[0] == scope.speciesSlot && row[1] == scope.outfitSlot && row[2] <= kMaxRuntimePetStates)
            offsets[row[2]] = rows->offset + index * rows->recordSize;
    }
    return true;
}

} // namespace

bool decodeRuntimeConfig(const RuntimeTable &table,
                                const AssetData::RuntimeManifest &manifest,
                                uint8_t speciesSlot,
                                uint8_t outfitSlot,
                                RuntimeContract &contract)
{
    if (speciesSlot == 0 || outfitSlot == 0)
        return false;
    const Source &source = table.source;
    const Section *assets = table.find(AssetRefs);
    const Section *animations = table.find(Animations);
    if (!assets || !animations || !table.find(DevicePetStats))
        return false;

    auto &config = contract.behavior;
    // The caller owns initialization and discards the configuration on failure.
    contract.table.assetManifest = manifest;
    contract.activeSpeciesSlot = speciesSlot;
    contract.activeOutfitSlot = outfitSlot;
    contract.schemaFingerprint = manifest.schemaFingerprint;
#if ENABLE_APPEARANCE_SELECTION
    if (const Section *choices = table.find(StartupSpecies))
    {
        const auto capacity = sizeof(contract.startupSpecies) / sizeof(contract.startupSpecies[0]);
        contract.startupSpeciesCount = choices->count < capacity ? choices->count : capacity;
        if (!source.read(choices->offset, &contract.startupSpecies[0][0], contract.startupSpeciesCount * 2U))
            return false;
    }
#endif
    config.manualDays = false;
    config.actionGateCount = 0;
    if (const Section *day = table.find(DayCycle))
    {
        uint8_t record[4];
        if (!readRecord(source, *day, 0, record)) return false;
        config.manualDays = record[0] != 0;
    }
    if (!readBank(table, DeviceDayResets, config.dayResets, config.dayResetCount)) return false;
    if (const Section *gates = table.find(ActionGates))
    {
        config.actionGatesOffset = gates->offset;
        config.actionGateCount = gates->count;
    }
#if ENABLE_STAT_EVENTS
    contract.statEvents.persistentStatEvents = (table.featureFlags & kPersistentStatEventsFeature) != 0;
    contract.statEvents.statEventTriggerCount = 0;
#if ENABLE_EVENT_LINKS
    const Section *links = table.find(EventLinks);
    contract.statEvents.linksOffset = links ? links->offset : 0;
    contract.statEvents.linkCount = links ? links->count : 0;
    contract.statEvents.startupActionPlusOne = 0;
    contract.statEvents.startupFollowing = 0;
    if (links)
    {
        uint8_t header[12];
        if (!readRecord(source, *links, 0, header)) return false;
        contract.statEvents.startupFollowing = header[6] | (header[7] << 8);
        contract.statEvents.linkCount -= contract.statEvents.startupFollowing;
        contract.statEvents.startupActionPlusOne = header[4] | (header[5] << 8);
    }
#endif
    if ((table.featureFlags & kStatEventsFeature) != 0)
    {
        const Section *triggers = table.find(EventTriggers);
        const Section *nodes = table.find(EventNodes);
        const Section *edges = table.find(EventEdges);
        const Section *conditions = table.find(EventConditions);
        const Section *effects = table.find(EventEffects);
        const Section *pages = table.find(EventPages);
        if (triggers == nullptr || nodes == nullptr || edges == nullptr || conditions == nullptr ||
            effects == nullptr || pages == nullptr)
            return false;
        contract.statEvents.statEventTriggersOffset = triggers->offset;
        contract.statEvents.statEventNodesOffset = nodes->offset;
        contract.statEvents.statEventEdgesOffset = edges->offset;
        contract.statEvents.statEventConditionsOffset = conditions->offset;
        contract.statEvents.statEventEffectsOffset = effects->offset;
        contract.statEvents.statEventPagesOffset = pages->offset;
        contract.statEvents.statEventTriggerCount = triggers->count;
        contract.statEvents.statEventNodeCount = nodes->count;
        contract.statEvents.statEventPageCount = pages->count;
    }
#endif
#if ENABLE_COLLECTION_CATALOG
    if (!loadCollectionCatalog(table, contract.table.collection, config.trackedActions, config.trackedActionCount))
        return false;
#else
    if ((table.featureFlags & kCollectionFeature) != 0) return false;
#endif
    const ActiveAssetScope scope = {speciesSlot, outfitSlot};
    const ScopedAnimations refs = {source, *assets, *animations, scope};
    if (!readBank(table, DevicePetStats, config.stats, config.statCount) ||
        ((table.featureFlags & kGuessGameFeature) != 0) != (table.find(DeviceGuessEffects) != nullptr)) return false;
#if ENABLE_GUESS_GAME
    if (!loadEffects(table, DeviceGuessEffects, config.statCount, config.guessEffects, config.guessEffectCount)) return false;
#endif
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    if (!loadEffects(table, DeviceInstructionEffects, kPetBehaviorSlotCount, contract.instruction.instructionEffects,
                     contract.instruction.instructionEffectCount)) return false;
#endif
    return decodeActions(table, refs, config) && indexIdleButtons(table, scope, contract.idleButtonOffsets) &&
           decodeRuntimePresentation(table, speciesSlot, outfitSlot, contract);
}

} // namespace RuntimeTableInternal
