#include "resources/RuntimeContractLoader.h"

#include "appearance/AppearanceLoader.h"
#include "resources/RuntimeTableBehavior.h"
#include "resources/detail/RuntimeTableFile.h"
#include "common/CopyResourceName.h"

namespace
{
bool load(SdFat *sd, uint8_t species, uint8_t outfit, RuntimeContract &config,
          AppearanceSelection *selection, bool *resolved, char *error, size_t capacity)
{
    copyResourceName(error, capacity, "");
    AssetData::RuntimeManifest manifest;
    BundleReader reader(sd);
    const char *fallback = "runtime.bin";
    // Keep the same file open through bundle configuration. Reopening it
    // evicts the header sector from SdFat's cache to read the FAT directory.
    RuntimeTableInternal::RuntimeTableFile file;
    const bool found = (selection || (species && outfit)) && file.openManifest(sd, manifest);
    if (!found || !reader.configureBundle(manifest.bundleId))
    {
        if (found) fallback = "asset data";
        config.reset();
        if (selection) *selection = {};
        if (resolved) *resolved = false;
    }
    else if (loadCompleteRuntimeTable(sd, manifest, reader, species, outfit, config, selection, resolved, &file))
        return true;
    const char *resource = reader.firstErrorResource();
    copyResourceName(error, capacity, resource && *resource ? resource : fallback);
    return false;
}

} // namespace

bool loadRuntimeContract(SdFat *sd,
                         uint8_t speciesSlot,
                         uint8_t outfitSlot,
                         RuntimeContract &config,
                         char *errorResource,
                         size_t errorResourceCapacity)
{
    return load(sd, speciesSlot, outfitSlot, config, nullptr, nullptr, errorResource, errorResourceCapacity);
}

bool loadInitialRuntimeContract(SdFat *sd,
                                AppearanceSelection &selection,
                                RuntimeContract &config,
                                bool &initialAppearanceResolved,
                                char *errorResource,
                                size_t errorResourceCapacity)
{
    return load(sd, 0, 0, config, &selection, &initialAppearanceResolved, errorResource, errorResourceCapacity);
}
