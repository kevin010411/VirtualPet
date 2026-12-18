#ifndef PET_STORAGE_H
#define PET_STORAGE_H

#include <SdFat.h>
#include "pet/Pet.h"

class PetStorage
{
public:
    explicit PetStorage(SdFat *ref_sd);

    bool save(const Pet &pet);
    enum class LoadResult : uint8_t { Restored, Missing, Incompatible, Failed };
    LoadResult restore(Pet &pet, uint32_t schemaFingerprint);
    bool load(Pet &pet, uint32_t schemaFingerprint)
    {
        return restore(pet, schemaFingerprint) == LoadResult::Restored;
    }
    char lastSaveSlot() const;
    uint32_t lastSaveSequence() const;

private:
    SdFat *sd;
    uint32_t nextSequence = 1;
    bool writeSlotA = true;
    char attemptedSaveSlot = 'A';
    uint32_t attemptedSaveSequence = 0;
};

#endif
