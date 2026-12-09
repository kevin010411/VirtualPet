#include "pet/PetStorage.h"

#include <assert.h>

int main()
{
    Pet pet;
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
        assert(!storage.load(ignored, pet.persistentState().schemaFingerprint));
        assert(storage.save(pet));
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
