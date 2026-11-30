#include "resources/AssetRuntimeContract.h"

#include <string.h>

namespace AssetData
{
bool sameBundleId(const BundleId &left, const BundleId &right)
{
    return memcmp(left.bytes, right.bytes, sizeof(left.bytes)) == 0;
}

bool animationReferenceExists(BundleReader &reader,
                              const AnimationRef &reference,
                              uint8_t versionIndex, AnimationRecord *metadata)
{
    if (!reference.valid() || versionIndex >= kMaxVersions)
        return false;
    AnimationRecord animation = {};
    return reader.resolveAnimation(reference.frameAddress(versionIndex), metadata ? *metadata : animation);
}
} // namespace AssetData
