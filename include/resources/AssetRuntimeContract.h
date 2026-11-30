#ifndef ASSET_RUNTIME_CONTRACT_H
#define ASSET_RUNTIME_CONTRACT_H

#include <SdFat.h>
#include <stdint.h>
#include "resources/BundleReader.h"

namespace AssetData
{
struct AnimationRef
{
    uint8_t speciesSlot = 0;
    uint8_t outfitSlot = 0;
    uint16_t animationId = 0;

    bool operator==(const AnimationRef &other) const
    {
        return speciesSlot == other.speciesSlot && outfitSlot == other.outfitSlot && animationId == other.animationId;
    }

    bool valid() const
    {
        return animationId > 0 && animationId <= kMaxRuntimeAnimationId &&
               ((speciesSlot == 0 && outfitSlot == 0) ||
                (speciesSlot != 0 && outfitSlot != 0));
    }

    AssetFrameAddress frameAddress(uint8_t versionIndex = 0, uint16_t frameIndex = 0) const
    {
        return {speciesSlot, outfitSlot, animationId, versionIndex, frameIndex};
    }

    bool shared() const { return speciesSlot == 0; }
};

bool sameBundleId(const BundleId &left, const BundleId &right);

struct RuntimeManifest
{
    BundleId bundleId = {};
    uint32_t schemaFingerprint = 0;
    uint32_t fileSize = 0;
    uint32_t fileCrc32 = 0;

    bool matches(const RuntimeManifest &other) const
    {
        return fileSize == other.fileSize && fileCrc32 == other.fileCrc32 &&
               schemaFingerprint == other.schemaFingerprint && sameBundleId(bundleId, other.bundleId);
    }
};

bool animationReferenceExists(BundleReader &reader,
                              const AnimationRef &reference,
                              uint8_t versionIndex = 0, AnimationRecord *metadata = nullptr);
} // namespace AssetData

#endif // ASSET_RUNTIME_CONTRACT_H
