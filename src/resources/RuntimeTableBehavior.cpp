#include "resources/RuntimeTableBehavior.h"

#include "resources/detail/RuntimeTableFile.h"
#include "resources/detail/RuntimeTableDecoders.h"
#include "appearance/detail/RuntimeTableAppearanceDecoder.h"

using namespace RuntimeTableInternal;

static bool decodeTable(const RuntimeTable &table, const AssetData::RuntimeManifest &manifest,
                        BundleReader &bundleReader, uint8_t speciesSlot, uint8_t outfitSlot,
                        RuntimeContract &config, AppearanceSelection *initialAppearance,
                        bool *initialAppearanceResolved)
{

    AppearanceSelection decodedInitial = {};
    bool decoded = true;
    if (initialAppearance != nullptr)
    {
        decoded = decodeInitialAppearance(table, bundleReader, decodedInitial);
        if (decoded)
        {
            speciesSlot = decodedInitial.speciesSlot;
            outfitSlot = decodedInitial.outfitSlot;
            if (initialAppearanceResolved != nullptr)
                *initialAppearanceResolved = true;
        }
    }
    decoded = decoded && decodeRuntimeConfig(table, manifest, speciesSlot, outfitSlot, config);
    if (decoded && initialAppearance == nullptr)
        decoded = decodeInitialAppearance(table, bundleReader, decodedInitial);
    if (decoded)
        decoded = AssetData::animationReferenceExists(bundleReader, config.behavior.idleAnimation);
    // The former second /runtime.bin read only checked these required
    // appearance sections. Keep that check after used asset references.
    if (decoded)
        decoded = validateAppearanceSections(table);
    if (!decoded)
        return false;
    if (initialAppearance != nullptr)
        *initialAppearance = decodedInitial;
    return true;
}

bool loadCompleteRuntimeTable(SdFat *sd,
                              const AssetData::RuntimeManifest &manifest,
                              BundleReader &bundleReader,
                              uint8_t speciesSlot,
                              uint8_t outfitSlot,
                              RuntimeContract &config,
                              AppearanceSelection *initialAppearance,
                              bool *initialAppearanceResolved,
                              RuntimeTableFile *opened)
{
    // Keep one configuration on memory-constrained targets. Runtime-contract
    // failures are fatal to the session, so decode into the caller-owned buffer
    // instead of retaining a second configuration on the startup stack.
    config.reset();
    if (initialAppearance != nullptr)
        *initialAppearance = {};
    if (initialAppearanceResolved != nullptr)
        *initialAppearanceResolved = false;
    if (!opened)
    {
        RuntimeTableFile file;
        if (!file.open(sd, manifest)) return false;
        return decodeTable(file.table(), manifest, bundleReader, speciesSlot, outfitSlot,
                           config, initialAppearance, initialAppearanceResolved);
    }
    if (!opened->readDirectory(sd, manifest)) return false;
    return decodeTable(opened->table(), manifest, bundleReader, speciesSlot, outfitSlot,
                       config, initialAppearance, initialAppearanceResolved);
}
