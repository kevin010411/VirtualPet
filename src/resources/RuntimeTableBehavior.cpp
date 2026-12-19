#include "resources/RuntimeTableBehavior.h"

#include "resources/detail/RuntimeTableFile.h"
#include "resources/detail/RuntimeTableDecoders.h"
#include "appearance/detail/RuntimeTableAppearanceDecoder.h"

using namespace RuntimeTableInternal;

static bool decodeTable(const RuntimeTable &table, const AssetData::RuntimeManifest &manifest,
                        BundleReader &bundleReader, uint8_t speciesSlot, uint8_t outfitSlot,
                        RuntimeContract &config, AppearanceSelection *initialAppearance,
                        bool *initialAppearanceResolved) {
    AppearanceSelection decodedInitial = {};
    if (initialAppearance) {
        if (!decodeInitialAppearance(table, bundleReader, decodedInitial)) return false;
        speciesSlot = decodedInitial.speciesSlot;
        outfitSlot = decodedInitial.outfitSlot;
        if (initialAppearanceResolved) *initialAppearanceResolved = true;
    }
    // Preserve failure order for restored appearances and their resource diagnostics.
    if (!decodeRuntimeConfig(table, manifest, speciesSlot, outfitSlot, config) ||
        (!initialAppearance && !decodeInitialAppearance(table, bundleReader, decodedInitial)) ||
        !AssetData::animationReferenceExists(bundleReader, config.behavior.idleAnimation) ||
        !validateAppearanceSections(table)) return false;
    if (initialAppearance) *initialAppearance = decodedInitial;
    return true;
}

bool loadCompleteRuntimeTable(SdFat *sd, const AssetData::RuntimeManifest &manifest, BundleReader &bundleReader,
                              uint8_t speciesSlot,
                              uint8_t outfitSlot,
                              RuntimeContract &config,
                              AppearanceSelection *initialAppearance,
                              bool *initialAppearanceResolved,
                              RuntimeTableFile *opened) {
    // Keep one configuration on memory-constrained targets. Runtime-contract
    // failures are fatal to the session, so decode into the caller-owned buffer
    // instead of retaining a second configuration on the startup stack.
    config.reset();
    if (initialAppearance != nullptr)
        *initialAppearance = {};
    if (initialAppearanceResolved != nullptr)
        *initialAppearanceResolved = false;
    if (!opened) {
        RuntimeTableFile file;
        if (!file.open(sd, manifest)) return false;
        return decodeTable(file.table(), manifest, bundleReader, speciesSlot, outfitSlot,
                           config, initialAppearance, initialAppearanceResolved);
    }
    if (!opened->readDirectory(sd, manifest)) return false;
    return decodeTable(opened->table(), manifest, bundleReader, speciesSlot, outfitSlot,
                       config, initialAppearance, initialAppearanceResolved);
}
