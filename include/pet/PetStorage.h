#pragma once

#include <SdFat.h>
#include "pet/Pet.h"

class PetStorage {
public:
    explicit PetStorage(SdFat *ref_sd);

    bool save(const Pet &pet);
    enum class LoadResult : uint8_t { Restored, Missing, Incompatible, Failed };
    LoadResult restore(Pet &pet, uint32_t schemaFingerprint);
    bool load(Pet &pet, uint32_t schemaFingerprint) {
        return restore(pet, schemaFingerprint) == LoadResult::Restored;
    }
    char lastSaveSlot() const;
    uint32_t lastSaveSequence() const;

    bool full() const { return exhausted; }
    bool hasReadOnlyPreview() const { return preview; }
    bool canStartSeparately() const { return canStart; }
    void requestSeparateStart() { freshRequested = true; }

private:
    SdFat *sd;
    uint32_t nextSequence = 1;
    uint8_t active = 0xff;
    uint8_t target = 0;
    uint8_t spare = 1;
    bool locked = false;
    bool freshRequested = false;
    bool canStart = false;
    bool exhausted = false;
    bool preview = false;
    char attemptedSaveSlot = 'A';
    uint32_t attemptedSaveSequence = 0;
};
