#include "appearance/detail/RuntimeTableAppearanceDecoder.h"
#include "resources/detail/RuntimeTableFile.h"
#include "pet/RuntimeValueResolver.h"

using namespace RuntimeTableInternal;

bool runtimeTableCatchUpDays(SdFat *sd, const AssetData::RuntimeManifest &manifest,
                            const PetBehaviorConfig &config,
                            const PetBehaviorStatValues &state,
                            const PetBehaviorDailyChangePauses &pauses,
                            uint32_t limit, uint32_t &days)
{
    days = petBehaviorCatchUpDays(config, state, pauses, limit);
    if (days <= 1) return true;
    RuntimeTableFile file;
    if (!file.open(sd, manifest)) return false;
    const RuntimeTable &table = file.table();
    // Read executable thresholds only. Exporter validation owns their shape
    // and references. Including inactive branches is conservative and avoids
    // retaining another table or caching stale thresholds across evolution.
    const SectionType types[] = {EvolutionConditions, OutfitUnlockConditions
#if ENABLE_COLLECTION_CATALOG
        , CollectionConditions
#endif
    };
    for (SectionType type : types)
    {
#if !ENABLE_DAILY_POST_PROCESSING
        if (type == EvolutionConditions || type == OutfitUnlockConditions) continue;
#endif
        const Section *section = table.find(type);
        if (section == nullptr) continue;
        for (uint16_t index = 0; index < section->count && days > 1; ++index)
        {
            uint8_t record[20];
            if (!readRecord(table.source, *section, index, record)) return false;
            RuntimeValueId valueId = readU16(record);
#if ENABLE_COLLECTION_CATALOG
            if (type == CollectionConditions)
            {
                if (record[0] >= kPetBehaviorSlotCount) continue;
                valueId = runtimeValueIdForPetStat(record[0]);
            }
#endif
            days = petBehaviorRangeChangeDays(config, state, pauses,
                {valueId, readI64(record + 2), readI64(record + 10)}, days);
        }
    }
    return true;
}

namespace
{
bool appearanceReferencesAvailable(const RuntimeTable &table)
{
    return (table.featureFlags & (1UL << 2)) != 0 &&
           table.find(AssetRefs) != nullptr && table.find(Animations) != nullptr;
}

bool openAppearanceSnapshot(SdFat *sd,
                            const AssetData::RuntimeManifest &manifest,
                            RuntimeTableFile &tableFile)
{
    return tableFile.open(sd, manifest) &&
           appearanceReferencesAvailable(tableFile.table());
}

struct EvolutionRecord
{
    uint8_t id[2];
    uint8_t sourceSpecies, targetSpecies, targetOutfit, conditionCount;
    uint8_t firstCondition[2], sourceAnimation[2], targetAnimation[2];
    EvolutionAnimationMode mode;
    uint8_t sourcePlaybackCount, targetPlaybackCount, reserved;
};
static_assert(sizeof(EvolutionRecord) == 16, "Evolution wire record size");

RuntimeValueContext runtimeValueContext(const PetStatSnapshot &stats,
                                        const ActivePetBehaviorStatSlots &activeSlots)
{
    return makeRuntimeValueContext(stats.customStats, activeSlots.mask(),
        stats.stage_days, stats.speciesSlot, stats.outfitSlot);
}

bool readPredicate(const Source &source, const Section &section,
                   uint16_t index, RuntimeRangePredicate &predicate)
{
    uint8_t record[20];
    if (!readRecord(source, section, index, record)) return false;
    predicate = {readU16(record), readI64(record + 2), readI64(record + 10)};
    return true;
}

bool matchConditions(const Source &source, const Section *section, uint16_t first,
                     uint8_t count, const RuntimeValueContext &context, bool &matched)
{
    for (uint8_t offset = 0; offset < count; ++offset)
    {
        RuntimeRangePredicate predicate;
        if (!section || !readPredicate(source, *section, first + offset, predicate)) return false;
        matched = matched && matchesRuntimeRange(predicate, context);
    }
    return true;
}

bool resolveAppearanceAnimation(const RuntimeTable &table, BundleReader &reader,
                                uint16_t reference, ActiveAssetScope scope,
                                AssetData::AnimationRef &animation)
{
    return resolveAnimation(table.source, *table.find(AssetRefs), *table.find(Animations),
                            reference, scope, animation) &&
           AssetData::animationReferenceExists(reader, animation);
}

struct SpeciesOutfitRange
{
    uint16_t first;
    uint16_t count;
    uint8_t entryOutfit;
};

bool outfitRangeForSpecies(const RuntimeTable &table, uint8_t speciesSlot,
                            SpeciesOutfitRange &range)
{
    const Section *species = table.find(Species);
    const Section *outfits = table.find(Outfits);
    if (species == nullptr || outfits == nullptr || speciesSlot == 0 ||
        speciesSlot > species->count)
        return false;
    uint8_t record[8] = {};
    if (!readRecord(table.source, *species, speciesSlot - 1U, record) ||
        record[0] != speciesSlot)
        return false;
    range.first = readU16(record + 2);
    range.count = readU16(record + 4);
    range.entryOutfit = record[1];
    return static_cast<uint32_t>(range.first) + range.count <= outfits->count;
}

bool readOutfitPair(const RuntimeTable &table, uint16_t index,
                    uint8_t speciesSlot, uint8_t outfitSlot,
                    uint8_t *outfit, uint8_t *unlock)
{
    const Section *outfits = table.find(Outfits);
    const Section *unlocks = table.find(OutfitUnlocks);
    return outfits != nullptr && unlocks != nullptr &&
           readRecord(table.source, *outfits, index, outfit) &&
           readRecord(table.source, *unlocks, index, unlock) &&
           outfit[0] == speciesSlot && outfit[1] == outfitSlot &&
           unlock[0] == speciesSlot && unlock[1] == outfitSlot;
}

bool findOutfitPair(const RuntimeTable &table, uint8_t speciesSlot, uint8_t outfitSlot,
                   uint8_t *outfit, uint8_t *unlock)
{
    SpeciesOutfitRange range = {};
    if (!outfitRangeForSpecies(table, speciesSlot, range) ||
        outfitSlot == 0 || outfitSlot > range.count)
        return false;
    const uint16_t index = static_cast<uint16_t>(range.first + outfitSlot - 1U);
    return readOutfitPair(table, index, speciesSlot, outfitSlot, outfit, unlock);
}
} // namespace

namespace RuntimeTableInternal
{
bool decodeInitialAppearance(const RuntimeTable &table, BundleReader &bundleReader,
                             AppearanceSelection &selection)
{
    if (!appearanceReferencesAvailable(table))
        return false;
    const Source &source = table.source;
    const Section *appearance = table.find(Appearance);
    uint8_t record[8] = {};
    AssetData::AnimationRef idle = {};
    if (appearance == nullptr || appearance->count == 0 ||
        !readRecord(source, *appearance, 0, record) ||
        !resolveAppearanceAnimation(table, bundleReader, readU16(record + 2), {record[0], record[1]}, idle))
        return false;
    selection.speciesSlot = record[0];
    selection.outfitSlot = record[1];
    return true;
}

bool validateAppearanceSections(const RuntimeTable &table)
{
    if (!appearanceReferencesAvailable(table) ||
        table.find(Appearance) == nullptr || table.find(Species) == nullptr ||
        table.find(Outfits) == nullptr || table.find(OutfitUnlocks) == nullptr)
        return false;
    return (table.featureFlags & (1UL << 3)) == 0 ||
           table.find(Evolutions) != nullptr;
}

} // namespace RuntimeTableInternal

bool validateRuntimeTableAppearance(SdFat *sd,
                                    const AssetData::RuntimeManifest &manifest)
{
    RuntimeTableFile tableFile;
    return tableFile.open(sd, manifest) && validateAppearanceSections(tableFile.table());
}

bool findRuntimeTableEvolutionTarget(SdFat *sd,
                                     const AssetData::RuntimeManifest &manifest,
                                     BundleReader &bundleReader,
                                     const ActivePetBehaviorStatSlots &activeSlots,
                                     const PetStatSnapshot &stats,
                                     AppearanceSelection &selection)
{
    selection = {};
    RuntimeTableFile tableFile;
    if (!openAppearanceSnapshot(sd, manifest, tableFile)) return false;
    const RuntimeTable &table = tableFile.table();
    if ((table.featureFlags & (1UL << 3)) == 0) return true;
    const Source &source = table.source;
    const Section *species = table.find(Species);
    const Section *outfits = table.find(Outfits);
    const Section *evolutions = table.find(Evolutions);
    const Section *conditions = table.find(EvolutionConditions);
    if (evolutions == nullptr)
        return false;
    const auto context = runtimeValueContext(stats, activeSlots);
    uint16_t nextCondition = 0;
    for (uint16_t index = 0; index < evolutions->count; ++index)
    {
        EvolutionRecord evolution;
        if (!readRecord(source, *evolutions, index, reinterpret_cast<uint8_t *>(&evolution)) ||
            static_cast<uint32_t>(nextCondition) + evolution.conditionCount >
                (conditions ? conditions->count : 0)) return false;
        if (evolution.mode != EvolutionAnimationMode::Disabled &&
            (table.featureFlags & kEvolutionPlaybackCountsFeature) == 0)
            return false;
        bool matched = stats.speciesSlot == evolution.sourceSpecies;
        if (!matchConditions(source, conditions, nextCondition, evolution.conditionCount, context, matched))
            return false;
        nextCondition = static_cast<uint16_t>(nextCondition + evolution.conditionCount);
        if (!matched || selection.speciesSlot != 0) continue;
        if (species == nullptr || outfits == nullptr ||
            evolution.targetSpecies == 0 ||
            evolution.targetSpecies > species->count ||
            evolution.targetOutfit == 0 ||
            evolution.targetOutfit > AssetData::kMaxOutfitsPerSpecies)
            return false;
        uint8_t targetSpecies[8] = {};
        uint8_t targetOutfit[8] = {};
        if (!readRecord(source, *species, evolution.targetSpecies - 1,
                        targetSpecies) ||
            evolution.targetOutfit > readU16(targetSpecies + 4))
            return false;
        const uint32_t targetOutfitIndex =
            static_cast<uint32_t>(readU16(targetSpecies + 2)) +
            evolution.targetOutfit - 1U;
        if (targetOutfitIndex >= outfits->count ||
            !readRecord(source, *outfits,
                        static_cast<uint16_t>(targetOutfitIndex), targetOutfit) ||
            targetOutfit[0] != evolution.targetSpecies ||
            targetOutfit[1] != evolution.targetOutfit)
            return false;
        AssetData::AnimationRef sourceAnimation = {};
        AssetData::AnimationRef targetAnimation = {};
        if (readU16(evolution.sourceAnimation) != kNone16 &&
            !resolveAppearanceAnimation(table, bundleReader, readU16(evolution.sourceAnimation),
                                        {stats.speciesSlot, stats.outfitSlot}, sourceAnimation))
            return false;
        if (readU16(evolution.targetAnimation) != kNone16 &&
            !resolveAppearanceAnimation(table, bundleReader, readU16(evolution.targetAnimation),
                                        {evolution.targetSpecies, evolution.targetOutfit}, targetAnimation))
            return false;
        selection.speciesSlot = evolution.targetSpecies;
        selection.outfitSlot = evolution.targetOutfit;
        selection.evolutionMode = evolution.mode;
        selection.sourceEvolutionAnimation = sourceAnimation;
        selection.targetEvolutionAnimation = targetAnimation;
        selection.sourceEvolutionPlaybackCount = evolution.sourcePlaybackCount;
        selection.targetEvolutionPlaybackCount = evolution.targetPlaybackCount;
    }
    return true;
}

bool loadRuntimeTableOutfits(SdFat *sd, const AssetData::RuntimeManifest &manifest,
                             uint8_t speciesSlot,
                             uint8_t unlockMask, uint8_t *outfits, size_t maxOutfits, size_t &outfitCount)
{
    outfitCount = 0;
    if (speciesSlot == 0 || outfits == nullptr || maxOutfits == 0)
        return false;
    RuntimeTableFile tableFile;
    if (!openAppearanceSnapshot(sd, manifest, tableFile)) return false;
    const RuntimeTable &table = tableFile.table();
    SpeciesOutfitRange range = {};
    if (!outfitRangeForSpecies(table, speciesSlot, range))
        return false;
    for (uint16_t offset = 0; offset < range.count; ++offset)
    {
        if (offset >= AssetData::kMaxOutfitsPerSpecies)
            return false;
        const uint16_t index = static_cast<uint16_t>(range.first + offset);
        uint8_t outfit[8] = {};
        uint8_t unlock[8] = {};
        if (!readOutfitPair(table, index, speciesSlot,
                            static_cast<uint8_t>(offset + 1U), outfit, unlock))
            return false;
        const bool unlocked = (unlockMask & (1U << (outfit[1] - 1U))) != 0;
        if (!unlocked && readU16(unlock + 3) == kNone16)
            continue;
        if (outfitCount >= maxOutfits)
            return false;
        outfits[outfitCount++] = outfit[1];
    }
    return outfitCount != 0;
}

bool findRuntimeTableOutfitPreview(SdFat *sd, const AssetData::RuntimeManifest &manifest,
                                   BundleReader &bundleReader, uint8_t speciesSlot,
                                   uint8_t outfitSlot, bool locked, OutfitPreview &preview)
{
    preview = {};
    if (speciesSlot == 0 || outfitSlot == 0)
        return false;
    RuntimeTableFile tableFile;
    if (!openAppearanceSnapshot(sd, manifest, tableFile)) return false;
    const RuntimeTable &table = tableFile.table();
    uint8_t outfit[8] = {};
    uint8_t unlock[8] = {};
    if (!findOutfitPair(table, speciesSlot, outfitSlot, outfit, unlock))
        return false;
    const uint16_t animationRef = locked ? readU16(unlock + 3) : readU16(outfit + 2);
    if (animationRef == kNone16 ||
        !resolveAppearanceAnimation(table, bundleReader, animationRef, {speciesSlot, outfitSlot}, preview.animation))
        return false;
    preview.speciesSlot = speciesSlot;
    preview.outfitSlot = outfitSlot;
    return preview.animation.valid();
}

bool resolveRuntimeTableOutfitUnlockMask(SdFat *sd,
                                         const AssetData::RuntimeManifest &manifest, uint8_t speciesSlot,
                                         const ActivePetBehaviorStatSlots &activeSlots,
                                         const PetStatSnapshot &stats, uint8_t currentMask, bool initialize,
                                         uint8_t &resolvedMask)
{
    resolvedMask = 0;
    if (speciesSlot == 0)
        return false;
    RuntimeTableFile tableFile;
    if (!openAppearanceSnapshot(sd, manifest, tableFile)) return false;
    const RuntimeTable &table = tableFile.table();
    const Source &source = table.source;
    const Section *unlocks = table.find(OutfitUnlocks);
    const Section *unlockConditions = table.find(OutfitUnlockConditions);
    if (!unlocks || !unlockConditions)
        return false;
    SpeciesOutfitRange range = {};
    if (!outfitRangeForSpecies(table, speciesSlot, range))
        return false;
    const auto context = runtimeValueContext(stats, activeSlots);
    uint8_t mask = initialize ? 0 : currentMask;
    for (uint16_t offset = 0; offset < range.count; ++offset)
    {
        const uint16_t index = static_cast<uint16_t>(range.first + offset);
        uint8_t unlock[8] = {};
        if (!readRecord(source, *unlocks, index, unlock) || unlock[0] != speciesSlot ||
            unlock[1] != offset + 1 || unlock[1] == 0 ||
            unlock[1] > AssetData::kMaxOutfitsPerSpecies ||
            unlock[2] > 2 || unlock[7] > 4 ||
            ((unlock[2] == 0) != (unlock[7] == 0)))
            return false;
        const bool unconditional = unlock[2] == 0;
        bool matching = unlock[2] == 1;
        if (!matchConditions(source, unlockConditions, readU16(unlock + 5), unlock[7], context, matching))
            return false;
        if ((initialize && (unconditional || unlock[1] == range.entryOutfit)) || matching)
            mask |= static_cast<uint8_t>(1U << (unlock[1] - 1U));
    }
    resolvedMask = mask;
    return true;
}

bool resolveRuntimeTableConsumableOutfitUnlock(
    SdFat *sd, const AssetData::RuntimeManifest &manifest,
    uint8_t speciesSlot, uint8_t outfitSlot,
    const ActivePetBehaviorStatSlots &activeSlots, const PetStatSnapshot &stats,
    PetStatSnapshot &consumedStats)
{
    consumedStats = {};
    RuntimeTableFile tableFile;
    if (!openAppearanceSnapshot(sd, manifest, tableFile)) return false;
    const RuntimeTable &table = tableFile.table();
    const Source &source = table.source;
    const Section *statRecords = table.find(PetStats);
    const Section *outfits = table.find(Outfits);
    const Section *unlocks = table.find(OutfitUnlocks);
    const Section *unlockConditions = table.find(OutfitUnlockConditions);
    if (outfits == nullptr || unlocks == nullptr || unlockConditions == nullptr ||
        statRecords == nullptr || speciesSlot == 0 || outfitSlot == 0)
        return false;
    uint8_t outfit[8] = {};
    uint8_t unlock[8] = {};
    if (!findOutfitPair(table, speciesSlot, outfitSlot, outfit, unlock) ||
        unlock[1] == 0 || unlock[1] > AssetData::kMaxOutfitsPerSpecies ||
        unlock[2] != 2 || unlock[7] == 0 || unlock[7] > 4)
        return false;
    const auto context = runtimeValueContext(stats, activeSlots);
    PetStatSnapshot result = stats;
    for (uint8_t offset = 0; offset < unlock[7]; ++offset)
    {
        RuntimeRangePredicate predicate;
        if (!readPredicate(source, *unlockConditions, readU16(unlock + 5) + offset, predicate) ||
            !matchesRuntimeRange(predicate, context))
            return false;
        const RuntimeValueId valueId = predicate.valueId;
        const int64_t cost = predicate.minimum;
        if (cost < 0)
            return false;
        if (valueId == kRuntimeValueStageDays)
        {
            if (static_cast<uint32_t>(cost) > result.stage_days)
                return false;
            result.stage_days -= static_cast<uint32_t>(cost);
        }
        else if (isRuntimeValueIdPetStat(valueId))
        {
            const uint8_t slot = runtimePetStatSlot(valueId);
            uint8_t stat[24] = {};
            if (slot >= PetStatSnapshot::kCustomStatCount ||
                !activeSlots.contains(slot) ||
                !readRecord(source, *statRecords, slot, stat))
                return false;
            const int64_t next = static_cast<int64_t>(result.customStats[slot]) - cost;
            if (next < readU32(stat + 6) || next > readU32(stat + 10))
                return false;
            result.customStats[slot] = static_cast<uint32_t>(next);
        }
        else
            return false;
    }
    consumedStats = result;
    return true;
}
