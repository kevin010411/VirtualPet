#ifndef EVOLUTION_CONTROLLER_H
#define EVOLUTION_CONTROLLER_H

#include "animation/Animation.h"
#include "appearance/AppearanceLoader.h"
#include "appearance/AppearanceChangeResult.h"

class AnimationController;
class Pet;
class AssetResources;

// Existing appearance operations; callers never receive Evolution stages.
class EvolutionHost
{
public:
    virtual AppearanceChangeResult enterSpecies(uint8_t speciesSlot, uint8_t outfitSlot) = 0;
    virtual void refreshBaseAnimation() = 0;

protected:
    ~EvolutionHost() = default;
};

// NoChange permits normal ticking; every other result consumes this turn.
// Failed requests a resource message, FatalFailure additionally stops the game.
enum class EvolutionResult : uint8_t
{
    NoChange,
    InProgress,
    Completed,
    Failed,
    FatalFailure,
};

class EvolutionController
{
public:
    EvolutionController(Pet &pet, AnimationController &animations,
                        AppearanceLoader &appearanceLoader, AssetResources &resources,
                        EvolutionHost &host);

    EvolutionResult check(bool fromPendingAction = false);
    EvolutionResult update(PlaybackResult result);
    // Forget an interrupted Evolution. Playback cancellation belongs to its owner.
    void cancel() { phase = Phase::None; }
    bool isActive() const { return phase != Phase::None; }

private:
    enum class Phase : uint8_t { None, Source, Target };
    Pet &pet;
    AnimationController &animations;
    AppearanceLoader &appearanceLoader;
    AssetResources &resources;
    EvolutionHost &host;
    Phase phase = Phase::None;
    AppearanceSelection target = {};
    bool fromPendingAction = false;

    bool play(AssetData::AnimationRef reference, uint8_t count);
    AppearanceChangeResult enterTarget();
    EvolutionResult commitTarget();
    EvolutionResult finish();
};

#endif // EVOLUTION_CONTROLLER_H
