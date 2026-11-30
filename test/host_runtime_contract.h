#pragma once

#include "resources/RuntimeTableBehavior.h"
#include "resources/detail/RuntimeTableDecoders.h"
#include "resources/detail/RuntimeTableFile.h"

inline bool loadFixtureContract(SdFat &sd, const AssetData::RuntimeManifest &manifest,
                                uint8_t species, uint8_t outfit, RuntimeContract &config)
{
    uint8_t scratch[AssetData::kIoScratchBytes] = {};
    BundleReader reader(&sd, scratch, sizeof(scratch));
    return reader.configureBundle(manifest.bundleId) &&
           loadCompleteRuntimeTable(&sd, manifest, reader, species, outfit, config);
}

// Some historical behavior/layout fixtures deliberately omit appearance sections.
inline bool loadFixtureRecords(SdFat &sd, const AssetData::RuntimeManifest &manifest,
                               uint8_t species, uint8_t outfit, RuntimeContract &config)
{
    RuntimeTableInternal::RuntimeTableFile file;
    config = {};
    return file.open(&sd, manifest) &&
           RuntimeTableInternal::decodeRuntimeConfig(file.table(), manifest, species, outfit, config);
}
