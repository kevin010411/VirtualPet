#include "pet/PetSession.h"

#include "appearance/AppearanceLoader.h"
#include "pet/Pet.h"
#include "pet/PetSaveController.h"
#include "pet/PetStorage.h"
#include "resources/AssetResources.h"

AppearanceChangeResult PetSession::changeSpecies(uint8_t speciesSlot, uint8_t outfitSlot, SpeciesChange change)
{
    const bool collection = change == SpeciesChange::Collection;
    const bool initialize = !collection || speciesSlot != pet.speciesSlot();
    if (change != SpeciesChange::Initial && !host.configureActiveAppearance(speciesSlot, outfitSlot))
        return AppearanceChangeResult::ConfigurationFailed;
    if (!pet.setSpeciesSlot(speciesSlot) || !pet.setOutfitSlot(outfitSlot))
    {
        if (!collection) resources.recordAssetDataErrorResource("pet appearance");
        return AppearanceChangeResult::PetStateRejected;
    }
    if (pet.evaluateDeath()) return AppearanceChangeResult::Applied;
    if (!resolveUnlockState(initialize))
    {
        if (!collection) resources.recordAssetDataErrorResource(loader.firstAssetDataErrorResource());
        return AppearanceChangeResult::UnlockFailed;
    }
#if ENABLE_SHOP
    bool changed;
    if (!host.prepareShopProgress(changed)) return AppearanceChangeResult::ConfigurationFailed;
#endif
    if (collection) pet.unlockOutfit(outfitSlot);
#if ENABLE_APPEARANCE_SELECTION
    if (change == SpeciesChange::StartupSelection)
    {
        pet.markFirstLaunchComplete();
        return saves.saveCollectionProgress(true, true) == PetSaveResult::Persisted
            ? AppearanceChangeResult::Applied : AppearanceChangeResult::SaveFailed;
    }
#endif
    if (saves.requestSave() != PetSaveResult::Failed) return AppearanceChangeResult::Applied;
    if (!collection)
        resources.recordAssetDataErrorResource(storage.lastSaveSlot() == 'B' ? "state_b.bin" : "state_a.bin");
    return AppearanceChangeResult::SaveFailed;
}

AppearanceChangeResult PetSession::applyOutfit(
    uint8_t outfitSlot, bool requiresUnlock)
{
    if (!host.configureActiveAppearance(pet.speciesSlot(), outfitSlot))
        return AppearanceChangeResult::ConfigurationFailed;
    if (requiresUnlock)
    {
        PetStatSnapshot consumedStats = {};
        if (!loader.resolveConsumableOutfitUnlock(
                pet.speciesSlot(), outfitSlot, pet.statSnapshot(), consumedStats))
            return AppearanceChangeResult::UnlockFailed;
        if (!pet.commitConsumableOutfitUnlock(outfitSlot, consumedStats))
            return AppearanceChangeResult::PetStateRejected;
    }
    else if (!pet.setSpeciesSlot(pet.speciesSlot()) || !pet.setOutfitSlot(outfitSlot))
        return AppearanceChangeResult::PetStateRejected;
    if (pet.evaluateDeath()) return AppearanceChangeResult::Applied;
    return saves.requestSave() == PetSaveResult::Failed
        ? AppearanceChangeResult::SaveFailed : AppearanceChangeResult::Applied;
}

bool PetSession::resolveUnlockState(bool initialize)
{
    return resolveOutfitUnlocks(initialize) && saves.applyCollectionGrants();
}

bool PetSession::resolveOutfitUnlocks(bool initialize)
{
    uint8_t mask = 0;
    if (!loader.resolveOutfitUnlockMask(
            pet.speciesSlot(), pet.statSnapshot(), pet.outfitUnlockMask(), initialize, mask))
        return false;
    pet.initializeOutfitUnlockMask(mask);
    return true;
}

bool PetSession::refreshUnlockState(bool initialize, bool persist)
{
    const uint8_t previousMask = pet.outfitUnlockMask();
    return resolveUnlockState(initialize) &&
           (!persist || pet.outfitUnlockMask() == previousMask ||
            saves.requestSave() != PetSaveResult::Failed);
}
