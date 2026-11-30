#include "pet/PetSession.h"

#include "appearance/AppearanceLoader.h"
#include "resources/AssetResources.h"
#include "pet/Pet.h"
#include "pet/PetStorage.h"
#include "pet/PetSaveController.h"
#include "pet/PetBehaviorRuntime.h"
#include "resources/RuntimeContractLoader.h"
#if ENABLE_COLLECTION_CATALOG
#include "collection/CollectionCatalog.h"
#endif

PetSession::PetSession(Pet &pet, PetSaveController &saves, PetStorage &storage,
                       AssetResources &resources, AppearanceLoader &loader, PetSessionHost &host)
    : pet(pet), storage(storage), resources(resources), loader(loader), saves(saves), host(host)
{
}

bool PetSession::prepare(RuntimeContract &config, PetBehaviorRuntime &runtime)
{
    SdFat *sd = resources.sdCard();
    // Runtime preparation failure is terminal until reboot. Pet-state failure
    // remains retryable, as in the existing two-stage startup flow.
    if (preparationState != State::NotPrepared && preparationState != State::Ready &&
        preparationState != State::PetStateFailed)
        return false;
    preparationState = State::ContractFailed;
    AppearanceSelection initial = {};
    bool resolved = false;
    char resource[20] = {};
    if (!loadInitialRuntimeContract(sd, initial, config, resolved, resource, sizeof(resource)))
    {
        if (resolved)
        {
            resources.recordAssetDataErrorResource(resource);
            preparationState = State::ActiveAppearanceFailed;
        }
        return false;
    }
    initialSpeciesSlot = initial.speciesSlot;
    initialOutfitSlot = initial.outfitSlot;
    preparationState = State::ActiveAppearanceFailed;
    if (!host.activateLoadedAppearance())
        return false;

    const bool restored = restoreSavedState(config.schemaFingerprint);
    if (!restored && !startNewLife(config, runtime))
    {
        preparationState = State::PetStateFailed;
        return false;
    }

    // Saved appearance is authoritative; do not evaluate evolution at startup.
    // Reuse the activated startup contract unless a compatible save differs.
    preparationState = State::RestoredAppearanceFailed;
    if (restored &&
        (pet.speciesSlot() != config.activeSpeciesSlot ||
         pet.outfitSlot() != config.activeOutfitSlot) &&
        !host.configureActiveAppearance(pet.speciesSlot(), pet.outfitSlot()))
        return false;

    preparationState = State::UnlockFailed;
    if (pet.evaluateDeath())
    {
        preparationState = State::Ready;
        return true;
    }
#if ENABLE_COLLECTION_CATALOG
    bool collectionChanged = false;
    if (!evaluateCollectionCatalog(sd, config.table, pet, collectionChanged)) return false;
#endif
    const bool ready = restored
        ? refreshUnlockState(false)
        : changeSpecies(pet.speciesSlot(), pet.outfitSlot(),
              SpeciesChange::Initial) == AppearanceChangeResult::Applied;
    if (!ready)
        return false;
#if ENABLE_COLLECTION_CATALOG
    if (collectionChanged && !storage.save(pet)) return false;
#endif
#if ENABLE_SHOP
    if (restored)
    {
        bool changed;
        if (!host.prepareShopProgress(changed)) return false;
        if (changed && !storage.save(pet))
        {
            preparationState = State::PetStateFailed;
            return false;
        }
    }
#endif
    preparationState = State::Ready;
    return true;
}

AppearanceChangeResult PetSession::reset(RuntimeContract &config, PetBehaviorRuntime &runtime)
{
    if (preparationState != State::Ready)
        return AppearanceChangeResult::PetStateRejected;
    const PersistedPetState previous = pet.persistentState();
    const AppearanceChangeResult result = resetLife(config, runtime, previous);
    if (result == AppearanceChangeResult::Applied) return result;
    pet.restoreState(previous);
    return host.configureActiveAppearance(pet.speciesSlot(), pet.outfitSlot())
        ? result : AppearanceChangeResult::ConfigurationFailed;
}

AppearanceChangeResult PetSession::resetLife(const RuntimeContract &config, PetBehaviorRuntime &runtime,
                                             const PersistedPetState &previous)
{
#if ENABLE_STAT_EVENTS
    const bool completedRound = pet.isRoundComplete();
#elif ENABLE_COLLECTION_GAME_EVENTS
    constexpr bool completedRound = false;
#endif
    if (!host.configureActiveAppearance(initialSpeciesSlot, initialOutfitSlot))
        return AppearanceChangeResult::ConfigurationFailed;
    if (!startNewLife(config, runtime)) return AppearanceChangeResult::PetStateRejected;
#if ENABLE_COLLECTION_GAME_EVENTS
    if (completedRound || config.table.collection.retainCollectionOnRestart)
        pet.retainCollectionFrom(previous);
#elif ENABLE_STAT_EVENTS
    if (completedRound) pet.retainCollectionFrom(previous);
#endif
    if (!resolveUnlockState(true))
    {
        resources.recordAssetDataErrorResource(loader.firstAssetDataErrorResource());
        return AppearanceChangeResult::UnlockFailed;
    }
#if ENABLE_COLLECTION_CATALOG || ENABLE_SHOP
    bool changed = false;
#endif
#if ENABLE_COLLECTION_CATALOG
    if (!evaluateCollectionCatalog(resources.sdCard(), config.table, pet, changed))
        return AppearanceChangeResult::ConfigurationFailed;
#endif
#if ENABLE_SHOP
    if (!host.prepareShopProgress(changed)) return AppearanceChangeResult::ConfigurationFailed;
#endif
    return storage.save(pet) ? AppearanceChangeResult::Applied : AppearanceChangeResult::SaveFailed;
}

bool PetSession::restoreSavedState(uint32_t fingerprint)
{
    if (!storage.load(pet, fingerprint)) return false;
    OutfitPreview preview = {};
    if (pet.speciesSlot() && pet.outfitSlot() &&
        loader.findOutfitPreview(pet.speciesSlot(), pet.outfitSlot(), false, preview))
        return true;
    storage.discard();
    return false;
}

bool PetSession::startNewLife(const RuntimeContract &config, PetBehaviorRuntime &runtime)
{
    pet.setDefaultState();
    pet.configureDeath(config.behavior.deathEnabled, config.behavior.deathStatMask);
    pet.setSchemaFingerprint(config.schemaFingerprint);
    runtime.initializeStats();
    return pet.setSpeciesSlot(initialSpeciesSlot) && pet.setOutfitSlot(initialOutfitSlot);
}

const char *PetSession::errorStage() const
{
    switch (preparationState)
    {
    case State::ContractFailed: return "runtime contract";
    case State::ActiveAppearanceFailed: return "active appearance";
    case State::PetStateFailed: return "pet state restore";
    case State::RestoredAppearanceFailed: return "restored appearance";
    case State::UnlockFailed: return "outfit unlocks";
    default: return nullptr;
    }
}
