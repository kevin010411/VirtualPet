#ifndef PET_SESSION_H
#define PET_SESSION_H

#include "appearance/AppearanceChangeResult.h"
#include "common/AppProfile.h"

class Pet;
class PetStorage;
class PetSaveController;
class AssetResources;
class AppearanceLoader;
class PetBehaviorRuntime;
struct RuntimeContract;
struct PersistedPetState;

// Game activates the loaded contract in its presentation/command modules.
class PetSessionHost
{
public:
    virtual bool configureActiveAppearance(uint8_t speciesSlot, uint8_t outfitSlot) = 0;
#if ENABLE_SHOP
    virtual bool prepareShopProgress(bool &changed) { changed = false; return true; }
#endif
    virtual bool activateLoadedAppearance() = 0;
protected:
    ~PetSessionHost() = default;
};

// Owns the policy for producing a runnable pet; no input, layout or playback.
class PetSession
{
public:
    // Outcome of prepare(), consumed after platform/display initialization.
    // reset() reports each attempt, including required configuration failure,
    // through its return value so Game applies fatal policy without a callback.
    enum class State : uint8_t
    {
        NotPrepared, Ready, ContractFailed, ActiveAppearanceFailed,
        PetStateFailed, RestoredAppearanceFailed, UnlockFailed,
    };

    PetSession(Pet &pet, PetSaveController &saves, PetStorage &storage,
               AssetResources &resources, AppearanceLoader &loader, PetSessionHost &host);
    bool prepare(RuntimeContract &config, PetBehaviorRuntime &runtime);
    AppearanceChangeResult reset(RuntimeContract &config, PetBehaviorRuntime &runtime);

    enum class SpeciesChange : uint8_t { Enter, Initial, Collection, StartupSelection };
    AppearanceChangeResult changeSpecies(uint8_t speciesSlot, uint8_t outfitSlot, SpeciesChange change = SpeciesChange::Enter);
    AppearanceChangeResult applyOutfit(uint8_t outfitSlot, bool requiresUnlock);
    bool refreshUnlockState(bool initialize, bool persist = true);
    bool resolveOutfitUnlocks(bool initialize);
    State state() const { return preparationState; }
    const char *errorStage() const;

private:
    Pet &pet;
    PetStorage &storage;
    AssetResources &resources;
    AppearanceLoader &loader;
    PetSaveController &saves;
    PetSessionHost &host;
    State preparationState = State::NotPrepared;
    uint8_t initialSpeciesSlot = 0;
    uint8_t initialOutfitSlot = 0;

    bool restoreSavedState(uint32_t fingerprint);
    bool startNewLife(const RuntimeContract &config, PetBehaviorRuntime &runtime);
    AppearanceChangeResult resetLife(const RuntimeContract &config, PetBehaviorRuntime &runtime,
                                     const PersistedPetState &previous);
    bool resolveUnlockState(bool initialize);
};

#endif
