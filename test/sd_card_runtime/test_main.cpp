#include <stdio.h>
#include <fstream>
#include <iterator>
#include <vector>

#include "appearance/RuntimeTableAppearance.h"
#include "resources/RuntimeTableBehavior.h"
#include "pet/PetBehaviorStatSlot.h"
#include "display/FrameDecoder.h"
#include "resources/BundleReader.h"

namespace
{
uint16_t readU16(const std::vector<uint8_t> &bytes, size_t offset)
{
    return static_cast<uint16_t>(bytes[offset] | (static_cast<uint16_t>(bytes[offset + 1]) << 8));
}

uint32_t readU32(const std::vector<uint8_t> &bytes, size_t offset)
{
    return static_cast<uint32_t>(bytes[offset]) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<uint32_t>(bytes[offset + 3]) << 24);
}

bool decodeAllFrames(BundleReader &reader, const std::filesystem::path &root)
{
    std::ifstream input(root / "assets/frames0.data", std::ios::binary);
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (bytes.size() < AssetData::kFrameVolumeHeaderSize) return false;
    const uint16_t scopes = readU16(bytes, 30);
    uint8_t readBuffer[FrameDecoder::kDataReadBufferBytes] = {};
    uint16_t lineBuffer[FrameDecoder::kLineBufferPixels] = {};
    Adafruit_ST7735 display;
    for (uint16_t scope = 0; scope < scopes; ++scope)
    {
        const size_t entry = AssetData::kFrameVolumeHeaderSize + size_t(scope) * 8;
        if (entry + 8 > bytes.size()) return false;
        const uint32_t groups = readU32(bytes, entry);
        if (!groups) continue;
        const uint16_t first = readU16(bytes, entry + 4), last = readU16(bytes, entry + 6);
        if (!first || last < first || last > AssetData::kMaxRuntimeAnimationId) return false;
        const uint8_t species = scope ? (scope - 1) / 8 + 1 : 0;
        const uint8_t outfit = scope ? (scope - 1) % 8 + 1 : 0;
        for (uint16_t id = first; id <= last; ++id)
        {
            const size_t group = groups + size_t(id - first) * 6;
            if (group + 6 > bytes.size()) return false;
            const uint16_t variants = readU16(bytes, group + 4);
            AssetData::AssetFrameAddress address{species, outfit, id, 0, 0};
            if (reader.animationVersionCount(address) != variants) return false;
            for (uint16_t v = 0; v < variants; ++v)
            {
                address.versionIndex = static_cast<uint8_t>(v);
                AssetData::AnimationRecord record;
                if (!reader.resolveAnimation(address, record)) return false;
                for (address.frameIndex = 0; address.frameIndex < record.frameCount; ++address.frameIndex)
                    if (!FrameDecoder::showDataFrame(reader, address, &display, readBuffer, sizeof(readBuffer),
                            lineBuffer, FrameDecoder::kLineBufferPixels, 0, 32, FrameDecoder::kWorkingBatchLines))
                    {
                        printf("frame decode failed: species=%u outfit=%u animation=%u version=%u frame=%u resource=%s\n",
                               species, outfit, id, v, address.frameIndex, reader.firstErrorResource());
                        return false;
                    }
            }
        }
    }
    return true;
}
}

int main(int argc, char **argv)
{
    if (argc != 2)
        return 64;

    SdFat sd(argv[1]);
    AssetData::RuntimeManifest manifest = {};
    if (!loadRuntimeManifest(&sd, manifest))
    {
        puts("runtime.bin envelope failed");
        return 1;
    }

    uint8_t scratch[AssetData::kIoScratchBytes] = {};
    BundleReader reader(&sd, scratch, sizeof(scratch));
    if (!reader.configureBundle(manifest.bundleId))
    {
        puts("bundle configuration failed");
        return 2;
    }

    RuntimeContract config = {};
    AppearanceSelection initialAppearance = {};
    bool initialAppearanceResolved = false;
    if (!loadCompleteRuntimeTable(&sd, manifest, reader, 0, 0, config,
                                  &initialAppearance, &initialAppearanceResolved))
    {
        printf("runtime decode failed: %s\n", reader.firstErrorResource());
        return 3;
    }

    ActivePetBehaviorStatSlots slots(config.behavior);
    PetStatSnapshot stats = {};
    stats.speciesSlot = 1;
    stats.outfitSlot = 1;
    if (!validateRuntimeTableAppearance(&sd, manifest))
    {
        printf("appearance validation failed: %s\n", reader.firstErrorResource());
        return 4;
    }

    if (!initialAppearanceResolved)
    {
        printf("initial appearance failed: %s\n", reader.firstErrorResource());
        return 6;
    }
    stats.speciesSlot = initialAppearance.speciesSlot;
    stats.outfitSlot = initialAppearance.outfitSlot;
    uint8_t unlockMask = 0;
    if (!resolveRuntimeTableOutfitUnlockMask(
            &sd, manifest, initialAppearance.speciesSlot, slots,
            stats, 0, true, unlockMask))
    {
        printf("initial unlock failed: species=%u outfit=%u resource=%s\n",
               initialAppearance.speciesSlot, initialAppearance.outfitSlot,
               reader.firstErrorResource());
        return 7;
    }
    if (initialAppearance.outfitSlot == 0 || initialAppearance.outfitSlot > 8 ||
        (unlockMask & (1U << (initialAppearance.outfitSlot - 1U))) == 0)
    {
        printf("initial outfit remains locked: species=%u outfit=%u mask=%u\n",
               initialAppearance.speciesSlot, initialAppearance.outfitSlot, unlockMask);
        return 8;
    }

    uint8_t outfitOptions[AssetData::kMaxOutfitsPerSpecies] = {};
    size_t outfitCount = 0;
    if (!loadRuntimeTableOutfits(
            &sd, manifest, initialAppearance.speciesSlot, unlockMask,
            outfitOptions, AssetData::kMaxOutfitsPerSpecies, outfitCount))
    {
        printf("outfit options failed: species=%u resource=%s\n",
               initialAppearance.speciesSlot, reader.firstErrorResource());
        return 9;
    }
    for (size_t index = 0; index < outfitCount; ++index)
    {
        const uint8_t outfitSlot = outfitOptions[index];
        const bool locked = (unlockMask & (1U << (outfitSlot - 1U))) == 0;
        OutfitPreview preview = {};
        if (!findRuntimeTableOutfitPreview(
                &sd, manifest, reader, initialAppearance.speciesSlot,
                outfitSlot, locked, preview))
        {
            printf("outfit preview failed: species=%u outfit=%u locked=%u resource=%s\n",
                   initialAppearance.speciesSlot, outfitSlot, locked,
                   reader.firstErrorResource());
            return 10;
        }
        uint8_t readBuffer[FrameDecoder::kDataReadBufferBytes] = {};
        uint16_t lineBuffer[FrameDecoder::kLineBufferPixels] = {};
        Adafruit_ST7735 display;
        const AssetData::AssetFrameAddress address{
            preview.animation.speciesSlot, preview.animation.outfitSlot,
            preview.animation.animationId, 0, 0};
        if (!FrameDecoder::showDataFrame(
                reader, address, &display, readBuffer, sizeof(readBuffer),
                lineBuffer, FrameDecoder::kLineBufferPixels, 0, 32,
                FrameDecoder::kWorkingBatchLines))
        {
            printf("outfit preview frame failed: species=%u outfit=%u locked=%u resource=%s\n",
                   initialAppearance.speciesSlot, outfitSlot, locked,
                   reader.firstErrorResource());
            return 11;
        }
    }

    const std::filesystem::path root(argv[1]);
    if (!decodeAllFrames(reader, root))
        return 5;

    printf("valid: stats=%u actions=%u status=%u initial=%u/%u unlock=%u\n",
           config.behavior.statCount, config.behavior.actionCount, config.statusSets.count,
           initialAppearance.speciesSlot, initialAppearance.outfitSlot, unlockMask);
    return 0;
}
