#include "resources/detail/RuntimeTableReader.h"
#include <limits.h>
#include <string.h>
#include "common/AppProfile.h"

namespace RuntimeTableInternal
{
namespace
{
constexpr uint8_t kMagic[4] = {'V', 'P', 'R', 'T'};
constexpr uint16_t kDeviceVersion = 44;
constexpr uint16_t kStartupSpeciesVersion = 45;
constexpr uint16_t kHeaderSize = 64;
constexpr uint16_t kSectionEntrySize = 16;
constexpr uint32_t kMaxFileSize = 16777216UL;

uint16_t recordSizeFor(uint16_t type)
{
    switch (type)
    {
#define RUNTIME_SECTION(name, id, size) case name: return size;
#include "resources/detail/RuntimeTableSections.def"
#undef RUNTIME_SECTION
    default: return 0;
    }
}

bool readEnvelope(const Source &source, AssetData::RuntimeManifest &manifest,
                  uint16_t &sectionCount, uint32_t &featureFlags)
{
    uint8_t header[kHeaderSize] = {};
    if (source.size < kHeaderSize || source.size > kMaxFileSize ||
        !source.read(0, header, sizeof(header)) ||
        memcmp(header, kMagic, sizeof(kMagic)) != 0 ||
        readU16(header + 6) != kHeaderSize ||
        readU32(header + 8) != 0x01020304UL || readU32(header + 16) != source.size ||
        readU16(header + 26) != kSectionEntrySize)
        return false;
    const uint16_t version = readU16(header + 4);
    if (version != kDeviceVersion && !(ENABLE_EVENT_LINKS && version == 46) && (version != kStartupSpeciesVersion || !ENABLE_APPEARANCE_SELECTION))
        return false;

    featureFlags = readU32(header + 12);
    if ((featureFlags & kPetBehaviorFeature) == 0 ||
        (featureFlags & ~kKnownFeatures) != 0)
        return false;
#if !ENABLE_STAT_EVENTS
    if ((featureFlags & (kStatEventsFeature | kPersistentStatEventsFeature)) != 0) return false;
#endif
#if !ENABLE_COLLECTION_GAME_EVENTS
    if ((featureFlags & kCollectionGameEventsFeature) != 0) return false;
#endif
#if !ENABLE_CAPTURE_GAME
    if ((featureFlags & kCaptureGameV2Feature) != 0) return false;
#endif

    const AssetData::BundleId empty = {};
    memcpy(manifest.bundleId.bytes, header + 28, sizeof(manifest.bundleId.bytes));
    if (AssetData::sameBundleId(manifest.bundleId, empty)) return false;
    manifest.schemaFingerprint = readU32(header + 44);
    manifest.fileCrc32 = readU32(header + 48);
    manifest.fileSize = source.size;
    sectionCount = readU16(header + 24);
    if (sectionCount == 0 || sectionCount > kMaxSections)
        return false;
    return kHeaderSize + static_cast<uint32_t>(sectionCount) * kSectionEntrySize <= source.size;
}

bool readDirectory(const Source &source, Section *sections, uint16_t sectionCount)
{
    const uint32_t directoryEnd = kHeaderSize + static_cast<uint32_t>(sectionCount) * kSectionEntrySize;
    for (uint16_t index = 0; index < sectionCount; ++index)
    {
        uint8_t entry[kSectionEntrySize] = {};
        if (!source.read(
                           kHeaderSize + static_cast<uint32_t>(index) * kSectionEntrySize,
                           entry, sizeof(entry)))
            return false;
        Section &section = sections[index];
        const uint16_t type = readU16(entry);
        section.offset = readU32(entry + 4);
        section.count = readU16(entry + 8);
        const uint16_t recordSize = readU16(entry + 10);
        const uint32_t length = readU32(entry + 12);
        const uint16_t expectedRecordSize = recordSizeFor(type);
        const uint32_t expectedLength =
            static_cast<uint32_t>(section.count) * recordSize;
        if (expectedRecordSize == 0 ||
            recordSize != expectedRecordSize || length != expectedLength ||
            section.offset < directoryEnd ||
            section.offset > source.size || length > source.size - section.offset)
            return false;
        section.type = static_cast<uint8_t>(type);
        section.recordSize = static_cast<uint8_t>(recordSize);
    }
    return true;
}

} // namespace

const Section *RuntimeTableDirectory::find(SectionType type) const
{
    for (uint16_t index = 0; index < sectionCount; ++index)
        if (sections[index].type == type) return sections + index;
    return nullptr;
}

bool readRecord(const Source &source, const Section &section,
                uint16_t index, uint8_t *record)
{
    if (index >= section.count)
        return false;
    const uint32_t offset = section.offset +
                            static_cast<uint32_t>(index) * section.recordSize;
    return source.read(offset, record, section.recordSize);
}

bool readRuntimeTable(const Source &source,
                      const AssetData::RuntimeManifest &expectedManifest,
                      RuntimeTable &table,
                      const RuntimeTableDirectory *cached)
{
    if (expectedManifest.fileSize == 0)
        return false;
    table.source = source;
    AssetData::RuntimeManifest actual = {};
    if (!readEnvelope(source, actual, table.sectionCount, table.featureFlags) || !actual.matches(expectedManifest))
        return false;
    if (cached != nullptr && cached->sectionCount == table.sectionCount &&
        cached->featureFlags == table.featureFlags)
    {
        const uint16_t count = table.sectionCount;
        memcpy(table.sections, cached->sections, count * sizeof(Section));
        return true;
    }
    return readDirectory(source, table.sections, table.sectionCount);
}

bool readRuntimeManifest(const Source &source, AssetData::RuntimeManifest &manifest)
{
    uint16_t sectionCount;
    uint32_t featureFlags;
    if (readEnvelope(source, manifest, sectionCount, featureFlags)) return true;
    manifest = {};
    return false;
}

AnimationResolution resolveAnimation(const Source &source,
                                     const Section &assets,
                                     const Section &animations,
                                     uint16_t animationRef,
                                     const ActiveAssetScope &scope,
                                     AssetData::AnimationRef &resolved)
{
    resolved = {};
    if (animationRef == kNone16 || animationRef >= animations.count)
        return AnimationResolution::Failed;
    uint8_t animation[8] = {};
    if (!readRecord(source, animations, animationRef, animation))
        return AnimationResolution::Failed;
    const uint16_t runtimeId = readU16(animation + 2);
    const uint16_t firstAsset = readU16(animation + 4);
    const uint16_t assetCount = readU16(animation + 6);
    if (runtimeId == 0 || runtimeId > AssetData::kMaxRuntimeAnimationId || assetCount == 0 ||
        static_cast<uint32_t>(firstAsset) + assetCount > assets.count)
        return AnimationResolution::Failed;
    for (uint16_t offset = 0; offset < assetCount; ++offset)
    {
        uint8_t asset[12] = {};
        if (!readRecord(source, assets, static_cast<uint16_t>(firstAsset + offset), asset))
            return AnimationResolution::Failed;
        if (asset[2] == 2 ||
            (asset[2] == 1 && asset[3] == scope.speciesSlot && asset[4] == scope.outfitSlot))
        {
            resolved.speciesSlot = asset[2] == 2 ? 0 : asset[3];
            resolved.outfitSlot = asset[2] == 2 ? 0 : asset[4];
            resolved.animationId = runtimeId;
            return resolved.valid() ? AnimationResolution::Resolved : AnimationResolution::Failed;
        }
    }
    return AnimationResolution::OutOfScope;
}

bool resolveAssetReference(const Source &source, const Section &assets,
                           uint16_t reference, AssetData::AnimationRef &resolved)
{
    resolved = {};
    if (reference >= assets.count)
        return false;
    uint8_t asset[12] = {};
    if (!readRecord(source, assets, reference, asset))
        return false;
    const uint8_t scope = asset[2];
    if (scope != 1 && scope != 2)
        return false;
    resolved.speciesSlot = scope == 2 ? 0 : asset[3];
    resolved.outfitSlot = scope == 2 ? 0 : asset[4];
    resolved.animationId = readU16(asset + 6);
    return resolved.valid();
}

} // namespace RuntimeTableInternal
