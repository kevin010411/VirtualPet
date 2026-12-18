#ifndef RUNTIME_TABLE_BEHAVIOR_H
#define RUNTIME_TABLE_BEHAVIOR_H

#include <SdFat.h>
#include <stddef.h>
#include <stdint.h>
#include "resources/RuntimeContract.h"

class BundleReader;
struct AppearanceSelection;
namespace RuntimeTableInternal { class RuntimeTableFile; }

// Reads the bounded /runtime.bin envelope before any asset pack is configured.
// Export and the host inspector own complete catalog and integrity validation.
bool loadRuntimeManifest(SdFat *sd, AssetData::RuntimeManifest &manifest);
bool loadRuntimeIdleButtons(SdFat *sd, uint32_t offset, ButtonBindings &bindings);

// Loads execution-owned records from one validated /runtime.bin snapshot into
// caller-owned storage. Failure invalidates config and is fatal to the session;
// initialAppearanceResolved identifies whether initial appearance decoding passed.
bool loadCompleteRuntimeTable(SdFat *sd,
                              const AssetData::RuntimeManifest &manifest,
                              BundleReader &bundleReader,
                              uint8_t speciesSlot,
                              uint8_t outfitSlot,
                              RuntimeContract &config,
                              AppearanceSelection *initialAppearance = nullptr,
                              bool *initialAppearanceResolved = nullptr,
                              RuntimeTableInternal::RuntimeTableFile *opened = nullptr);

#endif // RUNTIME_TABLE_BEHAVIOR_H
