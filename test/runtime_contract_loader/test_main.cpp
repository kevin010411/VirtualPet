#include <assert.h>
#include <string.h>

#include "appearance/AppearanceLoader.h"
#include "resources/RuntimeContractLoader.h"
#include "resources/RuntimeTableBehavior.h"
#include "resources/detail/RuntimeTableFile.h"
#include "resources/BundleReader.h"

namespace
{
int manifestReads = 0;
int bundleConfigurations = 0;
int completeTableReads = 0;
bool manifestSucceeds = true;
bool bundleSucceeds = true;
bool tableSucceeds = true;
bool initialQuerySucceeds = true;
const char *bundleError = "";
AssetData::RuntimeManifest observedManifest = {};

void reset()
{
    manifestReads = 0;
    bundleConfigurations = 0;
    completeTableReads = 0;
    manifestSucceeds = true;
    bundleSucceeds = true;
    tableSucceeds = true;
    initialQuerySucceeds = true;
    bundleError = "";
    observedManifest = {};
}
} // namespace

using RuntimeTableInternal::RuntimeTableFile;
RuntimeTableFile::~RuntimeTableFile() = default;
bool RuntimeTableFile::openManifest(SdFat *, AssetData::RuntimeManifest &manifest)
{
    ++manifestReads;
    manifest.fileSize = 42;
    return manifestSucceeds;
}


bool BundleReader::configureBundle(const AssetData::BundleId &)
{
    ++bundleConfigurations;
    return bundleSucceeds;
}

const char *BundleReader::firstErrorResource() const
{
    return bundleError;
}

bool loadCompleteRuntimeTable(SdFat *, const AssetData::RuntimeManifest &manifest,
                              BundleReader &, uint8_t speciesSlot, uint8_t outfitSlot,
                              RuntimeContract &config,
                              AppearanceSelection *selection, bool *initialAppearanceResolved,
                              RuntimeTableFile *opened)
{
    assert(opened != nullptr);
    ++completeTableReads;
    config = {};
    if (selection != nullptr) *selection = {};
    if (initialAppearanceResolved != nullptr) *initialAppearanceResolved = false;
    observedManifest = manifest;
    if (selection != nullptr)
    {
        if (!initialQuerySucceeds)
            return false;
        selection->speciesSlot = 1;
        selection->outfitSlot = 1;
        *initialAppearanceResolved = true;
        speciesSlot = 1;
        outfitSlot = 1;
    }
    config.activeSpeciesSlot = speciesSlot;
    config.activeOutfitSlot = outfitSlot;
    return tableSucceeds;
}

int main()
{
    SdFat sd;
    RuntimeContract config = {};
    char error[20] = {};
    // An ordinary appearance change always refreshes the manifest.
    assert(loadRuntimeContract(&sd, 2, 3, config, error, sizeof(error)));
    assert(manifestReads == 1);
    assert(bundleConfigurations == 1 && completeTableReads == 1);
    assert(observedManifest.fileSize == 42);
    assert(config.activeSpeciesSlot == 2 && config.activeOutfitSlot == 3);
    assert(error[0] == '\0');

    reset();
    AppearanceSelection initial = {};
    bool initialResolved = false;
    assert(loadInitialRuntimeContract(&sd, initial, config,
                                      initialResolved, error, sizeof(error)));
    assert(initialResolved && initial.speciesSlot == 1 && initial.outfitSlot == 1);
    assert(manifestReads == 1 && bundleConfigurations == 1 && completeTableReads == 1);
    assert(observedManifest.fileSize == 42);

    reset();
    manifestSucceeds = false;
    assert(!loadInitialRuntimeContract(&sd, initial, config,
                                       initialResolved, error, sizeof(error)));
    assert(!initialResolved && strcmp(error, "runtime.bin") == 0);
    assert(config.activeSpeciesSlot == 0 && initial.speciesSlot == 0);
    assert(bundleConfigurations == 0 && completeTableReads == 0);

    reset();
    bundleSucceeds = false;
    bundleError = "shared.data";
    assert(!loadInitialRuntimeContract(&sd, initial, config,
                                       initialResolved, error, sizeof(error)));
    assert(!initialResolved && strcmp(error, "shared.data") == 0);
    assert(config.activeSpeciesSlot == 0 && initial.speciesSlot == 0);
    assert(manifestReads == 1 && completeTableReads == 0);

    reset();
    initialQuerySucceeds = false;
    assert(!loadInitialRuntimeContract(&sd, initial, config,
                                       initialResolved, error, sizeof(error)));
    assert(!initialResolved && strcmp(error, "runtime.bin") == 0);

    reset();
    tableSucceeds = false;
    assert(!loadInitialRuntimeContract(&sd, initial, config,
                                       initialResolved, error, sizeof(error)));
    assert(initialResolved && strcmp(error, "runtime.bin") == 0);

    // Later appearance changes still refresh the manifest.
    reset();
    assert(loadRuntimeContract(&sd, 4, 5, config, error, sizeof(error)));
    assert(manifestReads == 1);
    assert(observedManifest.fileSize == 42);
    assert(config.activeSpeciesSlot == 4 && config.activeOutfitSlot == 5);

    reset();
    manifestSucceeds = false;
    assert(!loadRuntimeContract(&sd, 4, 5, config, error, sizeof(error)));
    assert(strcmp(error, "runtime.bin") == 0);
    assert(bundleConfigurations == 0 && completeTableReads == 0);

    reset();
    bundleSucceeds = false;
    bundleError = "species1.pack";
    assert(!loadRuntimeContract(&sd, 2, 3, config, error, sizeof(error)));
    assert(strcmp(error, "species1.pack") == 0);
    assert(manifestReads == 1 && completeTableReads == 0);

    char shortError[5] = {'x', 'x', 'x', 'x', 'x'};
    assert(!loadRuntimeContract(&sd, 2, 3, config, shortError, sizeof(shortError)));
    assert(strcmp(shortError, "spec") == 0);

    reset();
    tableSucceeds = false;
    assert(!loadRuntimeContract(&sd, 2, 3, config, error, sizeof(error)));
    assert(strcmp(error, "runtime.bin") == 0);
    assert(manifestReads == 1 && completeTableReads == 1);

    reset();
    assert(!loadRuntimeContract(&sd, 0, 3, config, error, sizeof(error)));
    assert(strcmp(error, "runtime.bin") == 0);
    assert(manifestReads == 0 && bundleConfigurations == 0);
}
