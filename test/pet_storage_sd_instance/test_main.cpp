#include "pet/PetStorage.h"

#include <assert.h>

int main()
{
    Pet pet;
    for (int slots = 1; slots <= 2; ++slots)
    {
        SdFat sd;
        PetStorage storage(&sd);
        Pet saved, restored;
        saved.setStageDays(36);
        assert(storage.save(saved));
        if (slots == 2) { saved.setStageDays(37); assert(storage.save(saved)); }
        const auto schema = saved.persistentState().schemaFingerprint;
        const char *latest = slots == 2 ? "/state_b.bin" : "/state_a.bin";
        sd.failReads(latest, 2);
        assert(storage.restore(restored, schema) == PetStorage::LoadResult::Failed);
        assert(sd.exists("/state_a.bin") && sd.exists(latest));
        sd.failReads(latest, 1);
        assert(storage.load(restored, schema) && restored.stageDays() == saved.stageDays());
        sd.corrupt(latest);
        if (slots == 2) assert(storage.load(restored, schema) && restored.stageDays() == 36);
        else assert(storage.restore(restored, schema) == PetStorage::LoadResult::Failed);
        assert(sd.exists(latest));
    }
    {
        SdFat sd;
        PetStorage storage(&sd);

        // An older, larger save in the inactive slot must be replaced at the exact new size.
        const std::vector<uint8_t> oversized(sizeof(PersistedPetState) + 16);
        auto old = sd.open("/state_a.bin", O_WRONLY | O_CREAT);
        assert(old.write(oversized.data(), oversized.size()) == oversized.size());
        old.close();
        assert(storage.save(pet));
        assert(sd.exists("/state_a.bin"));

        Pet restored;
        assert(storage.load(restored, pet.persistentState().schemaFingerprint));
        assert(restored.speciesSlot() == pet.speciesSlot());
        assert(restored.outfitSlot() == pet.outfitSlot());
    }
    {
        SdFat sd;
        sd.failOpen(0x11, 0x22);
        PetStorage storage(&sd);
        assert(!storage.save(pet));
    }
    {
        SdFat sd;
        sd.seedReadOnly("/state_a.bin", {0x01, 0x02, 0x03});
        PetStorage storage(&sd);
        Pet ignored;
        const auto fingerprint = pet.persistentState().schemaFingerprint;
        assert(!storage.load(ignored, fingerprint));
        assert(!storage.save(pet) && storage.canStartSeparately());
        storage.requestSeparateStart();
        assert(storage.restore(ignored, fingerprint) == PetStorage::LoadResult::Missing);
        assert(storage.save(pet) && storage.lastSaveSlot() == 'B');
        assert(storage.save(pet) && storage.lastSaveSlot() == 'C');
        assert(sd.open("/state_a.bin", FILE_READ).fileSize() == 3);
        assert(PetStorage(&sd).load(ignored, fingerprint));
    }
    {
        SdFat sd;
        sd.limitWrite(12, 0x33, 0x44);
        PetStorage storage(&sd);
        assert(!storage.save(pet));
    }
    {
        SdFat sd;
        PetStorage storage(&sd);
        assert(storage.save(pet));
        pet.setCustomStat(0, 123);
        pet.configureCollection(17);
        pet.acquireCollection(0);
        sd.failSync(0x55, 0x66);
        assert(!storage.save(pet));
        sd.clearCardError(); // Reopening the card after reboot clears the latched I/O error.
        Pet restored;
        PetStorage reboot(&sd);
        assert(reboot.load(restored, pet.persistentState().schemaFingerprint));
        assert(restored.customStat(0) == 0);
        assert(!restored.isCollectionOwned(0));
    }
    {
        SdFat sd;
        Pet wide;
        assert(wide.setCustomStat(0, UINT32_MAX));
        PetStorage storage(&sd);
        assert(storage.save(wide));
        Pet restored;
        assert(storage.load(restored, wide.persistentState().schemaFingerprint));
        assert(restored.customStat(0) == UINT32_MAX);
    }
    return 0;
}
