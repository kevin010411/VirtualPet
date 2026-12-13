#include "appearance/detail/RuntimeTableAppearanceDecoder.h"
#include "resources/detail/RuntimeTableFile.h"
#include "appearance/SdAppearanceLoader.h"
#include "pet/PetBehaviorRuntimeRules.h"
#include "pet/RuntimeValueResolver.h"

using namespace RuntimeTableInternal;

SdAppearanceLoader::SdAppearanceLoader(SdFat *refSd)
    : sd(refSd), bundleReader(refSd)
{
}

void SdAppearanceLoader::configureRuntimeContract(const AssetData::RuntimeManifest &manifest, const PetBehaviorConfig &config)
{
    evolutionStatMask = activePetBehaviorStatMask(config);
    assetManifest = manifest;
    bundleReader.configureBundle(assetManifest.bundleId);
    queryFailed = false;
}

const char *SdAppearanceLoader::firstAssetDataErrorResource() const
{
    const char *pack = bundleReader.firstErrorResource();
    return pack != nullptr && pack[0] != '\0' ? pack : (queryFailed ? "runtime" : "");
}

bool SdAppearanceLoader::catchUpDays(const PetBehaviorConfig &config,
                            const PetStatSnapshot &state,
                            const PetBehaviorDailyChangePauses &pauses,
                            uint32_t limit, uint32_t &days)
{
    days = petBehaviorCatchUpDays(config, state, pauses, limit);
    if (days <= 1) return recordQueryResult(true);
    RuntimeTableFile file;
    if (!file.open(sd, assetManifest)) return recordQueryResult(false);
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
            if (!readRecord(table.source, *section, index, record)) return recordQueryResult(false);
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
    return recordQueryResult(true);
}

namespace
{
bool appearanceReferencesAvailable(const RuntimeTable &table)
{
    return (table.featureFlags & (1UL << 2)) != 0 &&
           table.find(AssetRefs) != nullptr && table.find(Animations) != nullptr;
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
                                        uint16_t activeStatMask)
{
    return makeRuntimeValueContext(stats.customStats, activeStatMask,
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
    if (count && (!section || uint32_t(first) + count > section->count)) return false;
    for (uint8_t offset = 0; offset < count; ++offset)
    {
        RuntimeRangePredicate predicate;
        if (!readPredicate(source, *section, first + offset, predicate)) return false;
        matched = matched && matchesRuntimeRange(predicate, context);
    }
    return true;
}

bool resolveAppearanceAnimation(const RuntimeTable &table, BundleReader &reader,
                                uint16_t reference, ActiveAssetScope scope,
                                AssetData::AnimationRef &animation, AssetData::AnimationRecord *metadata = nullptr)
{
    return resolveAnimation(table.source, *table.find(AssetRefs), *table.find(Animations),
                            reference, scope, animation) == AnimationResolution::Resolved &&
           AssetData::animationReferenceExists(reader, animation, 0, metadata);
}

struct SpeciesAppearance
{
    uint8_t firstOutfit[2], count, entryOutfit, initialMask, lockedPreviewMask, automaticMask;
    uint8_t firstEvolution[2], evolutionCount[2];
};
struct OutfitRule
{
    uint8_t preview[2], lockedPreview[2], firstCondition[2], conditionCount, mode;
};
static_assert(sizeof(SpeciesAppearance) == 11 && sizeof(OutfitRule) == 8, "Appearance wire layouts");

template <typename Record>
bool readAppearanceRow(const RuntimeTable &table, SectionType type, uint32_t index, Record &row)
{
    const Section *section = table.find(type);
    return section && index < section->count &&
           readRecord(table.source, *section, index, reinterpret_cast<uint8_t *>(&row));
}

bool readSpecies(const RuntimeTable &table, uint8_t slot, SpeciesAppearance &species)
{
    return slot && readAppearanceRow(table, AppearanceSpecies, slot - 1U, species) &&
           species.count <= AssetData::kMaxOutfitsPerSpecies;
}

bool readOutfit(const RuntimeTable &table, const SpeciesAppearance &species, uint8_t slot, OutfitRule &rule)
{
    return slot && slot <= species.count &&
           readAppearanceRow(table, AppearanceOutfits, uint32_t(readU16(species.firstOutfit)) + slot - 1U, rule);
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
        table.find(Appearance) == nullptr || table.find(AppearanceSpecies) == nullptr ||
        table.find(AppearanceOutfits) == nullptr)
        return false;
    return (table.featureFlags & (1UL << 3)) == 0 ||
           table.find(Evolutions) != nullptr;
}

} // namespace RuntimeTableInternal

template<class Lookup>
bool SdAppearanceLoader::query(Lookup lookup)
{
    RuntimeTableFile file;
    return recordQueryResult(file.open(sd, assetManifest) && appearanceReferencesAvailable(file.table()) &&
                             lookup(file.table()));
}

EvolutionLookupResult SdAppearanceLoader::findEvolutionTarget(const PetStatSnapshot &stats, AppearanceSelection &selection)
{
    selection = {};
    const bool loaded = query([&](const RuntimeTable &table) {
        if ((table.featureFlags & (1UL << 3)) == 0) return true;
        const Section *species = table.find(AppearanceSpecies);
        if (!species) return false;
        if (!stats.speciesSlot || stats.speciesSlot > species->count) return true;
        SpeciesAppearance plan;
        if (!readSpecies(table, stats.speciesSlot, plan)) return false;
        const Section *conditions = table.find(EvolutionConditions);
        const auto context = runtimeValueContext(stats, evolutionStatMask);
        for (uint16_t offset = 0; offset < readU16(plan.evolutionCount); ++offset)
        {
            EvolutionRecord evolution;
            const uint32_t index = uint32_t(readU16(plan.firstEvolution)) + offset;
#if ENABLE_EVENT_LINKS
            bool allowed = stats.requestedRoute == index;
            if (stats.requestedRoute == UINT16_MAX)
            {
                allowed = true;
                if (const Section *links = table.find(EventLinks))
                    for (uint16_t i = 0; i < links->count; ++i)
                    {
                        uint8_t link[12];
                        if (!table.source.read(links->offset + i * sizeof(link), link, sizeof(link))) return false;
                        if ((link[0] == 4 || link[0] == 7) && readU16(link + 4) == index)
                        {
                            allowed = false;
                            break;
                        }
                    }
            }
            if (!allowed) continue;
#endif
            if (!readAppearanceRow(table, Evolutions, index, evolution) ||
                evolution.sourceSpecies != stats.speciesSlot ||
                (evolution.mode != EvolutionAnimationMode::Disabled &&
                 (table.featureFlags & kEvolutionPlaybackCountsFeature) == 0)) return false;
            bool matched = true;
            if (!matchConditions(table.source, conditions, readU16(evolution.firstCondition),
                                 evolution.conditionCount, context, matched)) return false;
            if (!matched || selection.speciesSlot) continue;
            SpeciesAppearance target;
            if (!readSpecies(table, evolution.targetSpecies, target) ||
                !evolution.targetOutfit || evolution.targetOutfit > target.count) return false;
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
    });
    if (!loaded) return EvolutionLookupResult::LoadFailed;
    return selection.speciesSlot ? EvolutionLookupResult::Found : EvolutionLookupResult::NoTarget;
}

bool SdAppearanceLoader::loadOutfits(uint8_t speciesSlot, uint8_t unlockMask, uint8_t *outfits,
                                     size_t maxOutfits, size_t &outfitCount)
{
    outfitCount = 0;
    if (speciesSlot == 0 || outfits == nullptr || maxOutfits == 0)
        return recordQueryResult(false);
    return query([&](const RuntimeTable &table) {
        SpeciesAppearance species;
        if (!readSpecies(table, speciesSlot, species)) return false;
        const uint8_t visible = unlockMask | species.lockedPreviewMask;
        for (uint8_t slot = 1; slot <= species.count; ++slot)
        {
            if (!(visible & (1U << (slot - 1)))) continue;
            if (outfitCount >= maxOutfits) return false;
            outfits[outfitCount++] = slot;
        }
        return outfitCount != 0;
    });
}

bool SdAppearanceLoader::findOutfitPreview(uint8_t speciesSlot, uint8_t outfitSlot, bool locked, OutfitPreview &preview)
{
    preview = {};
    if (speciesSlot == 0 || outfitSlot == 0)
        return recordQueryResult(false);
    return query([&](const RuntimeTable &table) {
        SpeciesAppearance species;
        OutfitRule outfit;
        if (!readSpecies(table, speciesSlot, species) || !readOutfit(table, species, outfitSlot, outfit)) return false;
        AssetData::AnimationRecord record;
        const uint16_t animationRef = readU16(locked ? outfit.lockedPreview : outfit.preview);
        if (animationRef == kNone16 ||
            !resolveAppearanceAnimation(table, bundleReader, animationRef, {speciesSlot, outfitSlot}, preview.animation, &record))
            return false;
        preview.speciesSlot = speciesSlot;
        preview.outfitSlot = outfitSlot;
        preview.frameCount = record.frameCount;
        preview.frameIntervalMs = record.frameMs;
        return true;
    });
}

bool SdAppearanceLoader::resolveOutfitUnlockMask(uint8_t speciesSlot, const PetStatSnapshot &stats,
                                                uint8_t currentMask, bool initialize, uint8_t &resolvedMask)
{
    resolvedMask = 0;
    if (speciesSlot == 0)
        return recordQueryResult(false);
    return query([&](const RuntimeTable &table) {
        SpeciesAppearance species;
        if (!readSpecies(table, speciesSlot, species)) return false;
        uint8_t mask = initialize ? species.initialMask : currentMask;
        const auto context = runtimeValueContext(stats, evolutionStatMask);
        const Section *conditions = table.find(OutfitUnlockConditions);
        for (uint8_t slot = 1; slot <= species.count; ++slot)
        {
            const uint8_t bit = 1U << (slot - 1);
            if (!(species.automaticMask & bit)) continue;
            OutfitRule outfit;
            bool matched = true;
            if (!readOutfit(table, species, slot, outfit) || outfit.mode != 1 ||
                !outfit.conditionCount || outfit.conditionCount > 4 ||
                !matchConditions(table.source, conditions, readU16(outfit.firstCondition),
                                 outfit.conditionCount, context, matched)) return false;
            if (matched) mask |= bit;
        }
        resolvedMask = mask;
        return true;
    });
}

bool SdAppearanceLoader::resolveConsumableOutfitUnlock(uint8_t speciesSlot, uint8_t outfitSlot,
                                                      const PetStatSnapshot &stats, PetStatSnapshot &consumedStats)
{
    consumedStats = {};
    return query([&](const RuntimeTable &table) {
        const Source &source = table.source;
        const Section *statRecords = table.find(DevicePetStats);
        const Section *unlockConditions = table.find(OutfitUnlockConditions);
        SpeciesAppearance species;
        OutfitRule outfit;
        if (!statRecords || !unlockConditions || !readSpecies(table, speciesSlot, species) ||
            !readOutfit(table, species, outfitSlot, outfit) || outfit.mode != 2 ||
            !outfit.conditionCount || outfit.conditionCount > 4 ||
            uint32_t(readU16(outfit.firstCondition)) + outfit.conditionCount > unlockConditions->count)
            return false;
        const auto context = runtimeValueContext(stats, evolutionStatMask);
        PetStatSnapshot result = stats;
        for (uint8_t offset = 0; offset < outfit.conditionCount; ++offset)
        {
            RuntimeRangePredicate predicate;
            if (!readPredicate(source, *unlockConditions, readU16(outfit.firstCondition) + offset, predicate) ||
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
                    !(evolutionStatMask & (1U << slot)) ||
                    !readRecord(source, *statRecords, slot, stat))
                    return false;
                const int64_t next = static_cast<int64_t>(result.customStats[slot]) - cost;
                if (next < readU32(stat + 8) || next > readU32(stat + 12))
                    return false;
                result.customStats[slot] = static_cast<uint32_t>(next);
            }
            else
                return false;
        }
        consumedStats = result;
        return true;
    });
}
