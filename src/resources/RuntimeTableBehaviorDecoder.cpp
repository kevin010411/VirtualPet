#include "resources/detail/RuntimeTableDecoders.h"

#include <string.h>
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
        return resolveAnimation(source, assets, animations, reference, scope, animation);
    }
};

bool readActionEffect(const Source &source, const Section &effects, uint16_t index,
                      PetBehaviorActionEffectConfig &effect)
{
    uint8_t record[12];
    if (!readRecord(source, effects, index, record)) return false;
    effect = {record[0], static_cast<PetBehaviorEffectOperation>(record[1]), readI64(record + 2)};
    return true;
}

#if ENABLE_TRAINING_COURSES
template<typename Payload>
bool readSpeciesLayout(const RuntimeTable &table, SectionType type, uint8_t speciesSlot,
                       Payload &payload, bool &found)
{
    const Section *section = table.find(type);
    if (!section) return true;
    for (uint16_t index = 0; index < section->count; ++index)
    {
        uint8_t record[1 + sizeof(payload)];
        if (!readRecord(table.source, *section, index, record)) return false;
        if (record[0] != speciesSlot) continue;
        memcpy(payload, record + 1, sizeof(payload));
        found = true;
        break;
    }
    return true;
}
#endif

bool decodeStats(const Source &source, const Section &section, PetBehaviorConfig &config)
{
    if (section.count > kPetBehaviorSlotCount)
        return false;
    for (uint16_t index = 0; index < section.count; ++index)
    {
        uint8_t record[24] = {};
        if (!readRecord(source, section, index, record))
            return false;
        PetBehaviorStatConfig &stat = config.stats[index];
        stat.active = true;
        stat.initialValue = readU32(record + 2);
        stat.minValue = readU32(record + 6);
        stat.maxValue = readU32(record + 10);
        stat.dailyChange = readI64(record + 14);
    }
    config.statCount = static_cast<uint8_t>(section.count);
    return true;
}

#if ENABLE_DEATH
bool decodeDeathAnimation(const Source &source, const Section &assets,
                          const Section &animations, uint16_t reference,
                          const ActiveAssetScope &scope, PetBehaviorConfig &config)
{
    if (reference == kNone16) return true;
    uint8_t animation[8] = {};
    if (reference >= animations.count || !readRecord(source, animations, reference, animation)) return false;
    const uint16_t first = readU16(animation + 4), count = readU16(animation + 6);
    if (static_cast<uint32_t>(first) + count > assets.count) return false;
    for (uint16_t offset = 0; offset < count; ++offset)
    {
        uint8_t asset[12] = {};
        if (!readRecord(source, assets, static_cast<uint16_t>(first + offset), asset)) return false;
        if (asset[2] == 2 || (asset[2] == 1 && asset[3] == scope.speciesSlot && asset[4] == scope.outfitSlot))
            return resolveAnimation(source, assets, animations, reference, scope, config.deathAnimation);
    }
    return !config.deathEnabled;
}
#endif

bool decodePetStates(const ScopedAnimations &refs,
                     const Section *states,
                     const Section *defaultState,
                     PetBehaviorConfig &config)
{
    if (states == nullptr || defaultState == nullptr ||
        states->count > kMaxRuntimePetStates || defaultState->count != 1)
        return false;

    for (uint16_t index = 0; index < states->count; ++index)
    {
        uint8_t record[24] = {};
        AssetData::AnimationRef animation = {};
        if (!readRecord(refs.source, *states, index, record))
            return false;
        if (!refs.resolve(readU16(record + 20), animation))
            return false;

        RuntimePetStateConfig &state = config.petStates[index];
        state.predicate = {readU16(record + 2), readI64(record + 4), readI64(record + 12)};
        state.idleAnimation = animation;
    }

    uint8_t record[4] = {};
    if (!readRecord(refs.source, *defaultState, 0, record) ||
        !refs.resolve(readU16(record), config.idleAnimation))
        return false;

    config.petStateCount = static_cast<uint8_t>(states->count);
    return true;
}

bool decodeGuessEffects(const Source &source,
                        uint32_t featureFlags,
                        const Section *effects,
                        PetBehaviorConfig &config)
{
    if ((featureFlags & kGuessGameFeature) == 0)
        return effects == nullptr;
#if !ENABLE_GUESS_GAME
    return false;
#else
    if (effects == nullptr)
        return false;
    if (effects->count > kMaxPetBehaviorGuessEffects)
        return false;

    for (uint16_t index = 0; index < effects->count; ++index)
    {
        uint8_t record[14] = {};
        if (!readRecord(source, *effects, index, record) || (record[1] >= config.statCount && record[1] != UINT8_MAX))
            return false;

        PetBehaviorGuessEffectConfig &effect = config.guessEffects[index];
        effect.active = true;
        effect.outcome = static_cast<PetBehaviorGuessOutcome>(record[0]);
        effect.statSlot = record[1];
        effect.operation = static_cast<PetBehaviorEffectOperation>(record[2]);
        effect.value = readI64(record + 4);
    }
    config.guessEffectCount = static_cast<uint8_t>(effects->count);
    return true;
#endif
}

bool decodeActions(const ScopedAnimations &refs,
                   const Section &actions,
                   const Section &outcomes,
                   const Section *conditions,
                   const Section *effects,
                   PetBehaviorConfig &config)
{
    if (actions.count > kMaxPetBehaviorActions || outcomes.count > kMaxPetBehaviorActionOutcomes ||
        (conditions != nullptr && conditions->count > kMaxPetBehaviorActionConditions) ||
        (effects != nullptr && effects->count > kMaxPetBehaviorActionEffects))
        return false;
    config.actionEffectsStreamed = effects != nullptr && effects->count > kStoredPetBehaviorActionEffects;
    config.actionEffectsOffset = effects == nullptr ? 0 : effects->offset;
    uint16_t nextOutcome = 0;
    uint16_t nextCondition = 0;
    uint16_t nextEffect = 0;
    for (uint16_t actionIndex = 0; actionIndex < actions.count; ++actionIndex)
    {
        uint8_t actionRecord[16] = {};
        if (!readRecord(refs.source, actions, actionIndex, actionRecord))
            return false;
        const uint8_t outcomeCount = actionRecord[6];
        const uint8_t conditionCount = actionRecord[10];
        if (outcomeCount > kMaxPetBehaviorLotteryOutcomesPerAction ||
            conditionCount > kMaxPetBehaviorActionConditionsPerAction ||
            static_cast<uint32_t>(nextOutcome) + outcomeCount > outcomes.count ||
            (conditionCount != 0 && conditions == nullptr) ||
            static_cast<uint32_t>(nextCondition) + conditionCount >
                (conditions == nullptr ? 0 : conditions->count))
            return false;

        PetBehaviorActionConfig &action = config.actions[actionIndex];
        action.active = true;
        action.mode = static_cast<PetBehaviorActionMode>(actionRecord[1]);
        action.suspendDailyChangeDays = actionRecord[2];
        action.hasFallbackAnimation = (actionRecord[3] & 1U) != 0;
        action.effectsAfterPlayback = (actionRecord[3] & 2U) != 0;
        action.advanceDayAfterPlayback = (actionRecord[3] & 4U) != 0;
        action.evolutionAfterPlayback = (actionRecord[3] & 8U) != 0;
        action.firstOutcome = static_cast<uint8_t>(nextOutcome);
        action.outcomeCount = outcomeCount;
        action.firstCondition = static_cast<uint8_t>(nextCondition);
        action.conditionCount = conditionCount;

        for (uint8_t outcomeSlot = 0; outcomeSlot < outcomeCount; ++outcomeSlot)
        {
            uint8_t outcomeRecord[10] = {};
            if (!readRecord(refs.source, outcomes, nextOutcome, outcomeRecord) ||
                static_cast<uint32_t>(nextEffect) + readU16(outcomeRecord + 6) >
                    (effects == nullptr ? 0 : effects->count))
                return false;
            const uint16_t animationRef = readU16(outcomeRecord + 2);
            const uint16_t effectCount = readU16(outcomeRecord + 6);
            if (effectCount > kPetBehaviorSlotCount)
                return false;
            AssetData::AnimationRef animation = {};
            if (animationRef != kNone16 &&
                !refs.resolve(animationRef, animation))
                return false;

            PetBehaviorActionOutcomeConfig &outcome = config.actionOutcomes[nextOutcome];
            outcome.weight = outcomeRecord[0];
            outcome.animationPlayback.animation = animation;
            outcome.animationPlayback.playbackCount = outcomeRecord[1];
            const uint16_t selection = readU16(outcomeRecord + 8);
            outcome.animationPlayback.versionSelection = selection & 0x1f;
            outcome.animationPlayback.evolutionSpecies = selection >> 8;
            outcome.animationPlayback.evolutionOutfit = ((selection >> 5) & 7) + 1;
            outcome.firstEffect = nextEffect;
            outcome.effectCount = static_cast<uint8_t>(effectCount);

            const uint16_t endEffect = nextEffect + effectCount;
            if (!config.actionEffectsStreamed)
            {
                for (uint16_t i = nextEffect; i < endEffect; ++i)
                    if (!readActionEffect(refs.source, *effects, i, config.actionEffects[i])) return false;
            }
            nextEffect = endEffect;
            ++nextOutcome;
        }

        for (uint8_t conditionSlot = 0; conditionSlot < conditionCount; ++conditionSlot)
        {
            uint8_t conditionRecord[24] = {};
            if (conditions == nullptr ||
                !readRecord(refs.source, *conditions, nextCondition, conditionRecord))
                return false;
            PetBehaviorActionConditionConfig &condition =
                config.actionConditions[nextCondition];
            condition.priority = conditionRecord[0];
            condition.predicate = {readU16(conditionRecord + 2), readI64(conditionRecord + 8),
                                   readI64(conditionRecord + 16)};
            condition.animationPlayback.playbackCount = conditionRecord[4];
            if (readU16(conditionRecord + 6) != kNone16 &&
                !refs.resolve(readU16(conditionRecord + 6), condition.animationPlayback.animation))
                return false;
            ++nextCondition;
        }
    }
    config.actionCount = static_cast<uint8_t>(actions.count);
    config.actionOutcomeCount = static_cast<uint8_t>(nextOutcome);
    config.actionConditionCount = static_cast<uint8_t>(nextCondition);
    config.actionEffectCount = nextEffect;
    return true;
}

bool decodeFollowingAnimations(const ScopedAnimations &refs, const Section *playbacks,
                               PetBehaviorConfig &config)
{
    if (playbacks == nullptr) return true;
    if (playbacks->count > kMaxPetBehaviorFollowingAnimations + kMaxPetBehaviorActions) return false;
    uint8_t followingCount = 0;
    // Ordering, ordinal ownership and playback semantics are exporter-owned.
    // Firmware only bounds the referenced storage and resolves used resources.
    for (uint16_t index = 0; index < playbacks->count; ++index)
    {
        uint8_t record[6] = {};
        if (!readRecord(refs.source, *playbacks, index, record) || record[0] >= config.actionCount)
            return false;
        PetBehaviorActionConfig &action = config.actions[record[0]];
        if (record[5] == 1)
        {
            action.prelude.playbackCount = record[4];
            if (!refs.resolve(readU16(record + 2), action.prelude.animation)) return false;
            continue;
        }
        if (followingCount >= kMaxPetBehaviorFollowingAnimations ||
            action.followingAnimationCount >= kMaxPetBehaviorFollowingAnimationsPerAction)
            return false;
        if (action.followingAnimationCount == 0)
            action.firstFollowingAnimation = followingCount;
        PetBehaviorAnimationPlaybackConfig &playback = config.followingAnimations[followingCount++];
        playback.playbackCount = record[4];
        if (!refs.resolve(readU16(record + 2), playback.animation))
            return false;
        ++action.followingAnimationCount;
    }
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

bool decodeButtons(const Source &source, const Section &buttons, uint8_t species, uint8_t actionCount, ButtonBindings &bindings)
{
    if (buttons.count < kPetBehaviorButtonCount)
        return false;
    uint16_t first = 0;
    for (uint16_t index = kPetBehaviorButtonCount; index < buttons.count; index += kPetBehaviorButtonCount)
    {
        uint8_t record[8];
        if (!readRecord(source, buttons, index, record))
            return false;
        if (record[4] == species)
        {
            first = index;
            break;
        }
    }
    for (uint16_t index = 0; index < kPetBehaviorButtonCount; ++index)
    {
        uint8_t record[8] = {};
        if (!readRecord(source, buttons, first + index, record))
            return false;
        PetBehaviorButtonConfig &button = bindings.buttons[index];
        button.active = true;
        button.kind = static_cast<PetBehaviorButtonKind>(record[1]);
        const uint16_t target = readU16(record + 2);
        if (button.kind == PetBehaviorButtonKind::UserAction)
        {
            if (target >= actionCount)
                return false;
            button.actionSlot = static_cast<uint8_t>(target);
        }
        else if (button.kind == PetBehaviorButtonKind::SystemCommand)
        {
            if (findCompiledSystemCommand(static_cast<RuntimeSystemCommandId>(target)) == nullptr)
                return false;
            button.systemCommandId = static_cast<RuntimeSystemCommandId>(target);
        }
        else if (button.kind == PetBehaviorButtonKind::Menu)
        {
#if ENABLE_PROJECT_MENUS
            button.menuSlot = static_cast<uint8_t>(target);
#else
            return false;
#endif
        }
    }
    bindings.buttonCount = kPetBehaviorButtonCount;
    return true;
}

bool decodeStatus(const ScopedAnimations &refs,
                  uint32_t featureFlags,
                  const Section *sets,
                  const Section *conditions,
                  StatusSetsConfig &statusSets)
{
    const bool enabled = (featureFlags & kStatusFeature) != 0;
    if (!enabled)
        return sets == nullptr && conditions == nullptr;
    if (sets == nullptr || conditions == nullptr || sets->count == 0 ||
        sets->count > kMaxStatusSets || conditions->count > kMaxStatusSets * kMaxStatusConditions)
        return false;
    uint16_t nextCondition = 0;
    for (uint16_t setIndex = 0; setIndex < sets->count; ++setIndex)
    {
        uint8_t setRecord[12] = {};
        if (!readRecord(refs.source, *sets, setIndex, setRecord) ||
            setRecord[1] > kMaxStatusConditions ||
            static_cast<uint32_t>(nextCondition) + setRecord[1] > conditions->count)
            return false;
        StatusSetConfig &set = statusSets.sets[setIndex];
        set.conditionCount = setRecord[1];
        set.versionCount = readU16(setRecord + 6);
        if (!refs.resolve(readU16(setRecord + 2), set.animation))
            return false;
        for (uint8_t conditionIndex = 0; conditionIndex < set.conditionCount; ++conditionIndex)
        {
            uint8_t conditionRecord[20] = {};
            if (!readRecord(refs.source, *conditions, nextCondition, conditionRecord))
                return false;
            StatusSetCondition &condition = set.conditions[conditionIndex];
            condition.kind = static_cast<StatusConditionKind>(conditionRecord[0]);
            const uint16_t sourceValue = readU16(conditionRecord + 1);
            condition.valueId = condition.kind == StatusConditionKind::PetStatusAxis
                                    ? 0
                                    : sourceValue;
            condition.petStateMask = condition.kind == StatusConditionKind::PetStatusAxis
                                         ? sourceValue
                                         : 0;
            condition.levels = conditionRecord[3];
            condition.minValue = readI64(conditionRecord + 4);
            condition.maxValue = readI64(conditionRecord + 12);
            ++nextCondition;
        }
    }
    statusSets.count = static_cast<uint8_t>(sets->count);
    return true;
}

bool decodeAnimationAudio(const RuntimeTable &table, const Section &animations,
                          RuntimePlaybackConfig &config)
{
#if ENABLE_SEQUENCE_AUDIO
    const Section *bindings = table.find(AnimationAudio);
    if (bindings == nullptr) return true;
    const Section *references = table.find(AudioRefs);
    if (references == nullptr || bindings->count > AssetData::kMaxRuntimeAnimationId) return false;
    for (uint16_t index = 0; index < bindings->count; ++index)
    {
        uint8_t binding[4] = {}, animation[8] = {}, resource[12] = {};
        if (!readRecord(table.source, *bindings, index, binding) ||
            !readRecord(table.source, animations, readU16(binding), animation) ||
            !readRecord(table.source, *references, readU16(binding + 2), resource)) return false;
        const uint16_t runtimeId = readU16(animation + 2);
        // Bound only the storage actually dereferenced; exporter validates ownership.
        if (runtimeId == 0 || runtimeId > AssetData::kMaxRuntimeAnimationId) return false;
        config.animationAudio[runtimeId - 1] = {readU32(resource + 4), readU32(resource + 8)};
    }
#else
    if ((table.featureFlags & kSequenceAudioFeature) != 0) return false;
#endif
    return true;
}

} // namespace

bool decodeRuntimeTableBehavior(const RuntimeTable &table,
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
    const Section *stats = table.find(PetStats);
    const Section *actions = table.find(Actions);
    const Section *outcomes = table.find(ActionOutcomes);
    const Section *buttons = table.find(Buttons);
    if (assets == nullptr || animations == nullptr || stats == nullptr || actions == nullptr ||
        outcomes == nullptr || buttons == nullptr)
        return false;

    auto &config = contract.behavior;
    // The caller owns initialization and discards the configuration on failure.
    contract.table.assetManifest = manifest;
    contract.activeSpeciesSlot = speciesSlot;
    contract.activeOutfitSlot = outfitSlot;
    contract.schemaFingerprint = table.schemaFingerprint;
    config.manualDays = false;
    config.dayResetCount = 0;
    config.actionGateCount = 0;
    if (const Section *day = table.find(DayCycle))
    {
        uint8_t record[4];
        if (!readRecord(source, *day, 0, record)) return false;
        config.manualDays = record[0] != 0;
    }
    if (const Section *resets = table.find(DayResetEffects))
    {
        if (resets->count > kPetBehaviorSlotCount) return false;
        config.dayResetCount = resets->count;
        for (uint8_t i = 0; i < resets->count; ++i)
            if (!readActionEffect(source, *resets, i, config.dayResets[i])) return false;
    }
    if (const Section *gates = table.find(ActionGates))
    {
        config.actionGatesOffset = gates->offset;
        config.actionGateCount = gates->count;
    }
#if ENABLE_STAT_EVENTS
    contract.statEvents.persistentStatEvents = (table.featureFlags & kPersistentStatEventsFeature) != 0;
    contract.statEvents.statEventTriggerCount = 0;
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
#if ENABLE_CAPTURE_GAME
    contract.captureArtworkSpeciesSlot = 0;
    if (const Section *artwork = table.find(CaptureArtworkSpecies))
    {
        for (uint16_t index = 0; index < artwork->count; ++index)
        {
            uint8_t slot;
            if (!readRecord(source, *artwork, index, &slot)) return false;
            if (slot == speciesSlot)
            {
                contract.captureArtworkSpeciesSlot = slot;
                break;
            }
        }
    }
#endif
#if ENABLE_TRAINING_COURSES
    if (table.featureFlags & kTrainingCoursesFeature)
    {
        const Section *courses = table.find(TrainingCourses);
        if (courses == nullptr) return false;
        uint8_t courseCount = 0;
        for (uint16_t index = 0;
             index < courses->count && courseCount < InstructionRuntimeSettings::kMaxCourses; ++index)
        {
            uint8_t row[20];
            if (!readRecord(source, *courses, index, row)) return false;
            if (row[0] != speciesSlot) continue;
            auto &course = contract.instruction.trainingCourses[courseCount++];
            auto &training = course.settings;
            training.mode = static_cast<TrainingMode>(row[1]);
            training.gateSlot = row[2];
            training.completionSlot = row[3];
            training.gateValue = readU32(row + 4);
            training.scoreSlot = row[10];
            training.rounds = row[11];
            training.cueStart = row[12];
            training.cueEnd = row[13];
            training.frameMs = readU16(row + 14);
            training.cueMs = readU16(row + 16);
            training.passScore = row[18];
            training.frameCount = row[19];
            if (training.mode == TrainingMode::Timing &&
                !readSpeciesLayout(table, TimingHitFrames, speciesSlot, training.hitFrames, training.usesHitFrames))
                return false;
            if (training.mode == TrainingMode::OrderedMemory &&
                !readSpeciesLayout(table, OrderedMemoryLayouts, speciesSlot, training.recallPositions, training.customRecall))
                return false;
            if (!refs.resolve(readU16(row + 8), course.frames))
                return false;
        }
    }
#endif
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    if (const Section *instruction = table.find(InstructionResponseConfig))
    {
        uint8_t record[24] = {};
        if (!readRecord(source, *instruction, 0, record)) return false;
        contract.instruction.instructionSettings.roundCount = record[0];
        contract.instruction.instructionSettings.hard = record[1] != 0;
        contract.instruction.instructionSettings.noGoEnabled = (readU16(record + 6) & 1) != 0;
        contract.instruction.instructionSettings.typeWeights[0] = readU16(record + 20);
        contract.instruction.instructionSettings.typeWeights[1] = readU16(record + 22);
        contract.instruction.instructionSettings.answerMs = readU16(record + 2);
        contract.instruction.instructionSettings.feedbackMs = readU16(record + 4);
        for (uint8_t item = 0; item < 3; ++item)
        {
            contract.instruction.instructionSettings.targetWeights[item] = readU16(record + 14 + item * 2);
            if (!refs.resolve(readU16(record + 8 + item * 2), contract.instruction.instructionOptions[item])) return false;
        }
    }
    const Section *instructionEffects = table.find(InstructionResponseEffects);
    if (instructionEffects != nullptr)
    {
        for (uint16_t index = 0; index < instructionEffects->count; ++index)
        {
            uint8_t record[12];
            if (!readRecord(source, *instructionEffects, index, record)) return false;
            auto &effect = contract.instruction.instructionEffects[index];
            effect.group = record[0];
            effect.statSlot = record[1];
            effect.operation = static_cast<PetBehaviorEffectOperation>(record[2]);
            effect.value = readI64(record + 4);
        }
        contract.instruction.instructionEffectCount = static_cast<uint8_t>(instructionEffects->count);
    }
#endif
    const Section *death = table.find(DeathConfig);
    uint8_t deathRecord[8] = {};
    if (death == nullptr || death->count != 1 || !readRecord(source, *death, 0, deathRecord))
        return false;
#if ENABLE_DEATH
    config.deathEnabled = deathRecord[0] != 0;
    config.deathStatMask = readU16(deathRecord + 2);
    const uint16_t deathRef = readU16(deathRecord + 4);
    if (!decodeDeathAnimation(source, *assets, *animations, deathRef, scope, config))
        return false;
#else
    if (deathRecord[0] != 0) return false;
#endif
    return decodeStats(source, *stats, config) &&
           decodePetStates(refs, table.find(PetStates), table.find(DefaultPetState), config) &&
           decodeActions(refs, *actions, *outcomes, table.find(ActionConditions),
                         table.find(ActionEffects), config) &&
           decodeFollowingAnimations(refs, table.find(ActionPlaybacks), config) &&
           decodeAnimationAudio(table, *animations, contract.playback) &&
           decodeGuessEffects(source, table.featureFlags, table.find(GuessEffects), config) &&
           decodeButtons(source, *buttons, speciesSlot, config.actionCount, contract.buttons) &&
           indexIdleButtons(table, scope, contract.idleButtonOffsets) &&
           decodeStatus(refs, table.featureFlags, table.find(StatusSets),
                        table.find(StatusConditions), contract.statusSets);
}

} // namespace RuntimeTableInternal
