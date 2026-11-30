#include "appearance/EvolutionController.h"

#include "animation/AnimationController.h"
#include "pet/Pet.h"
#include "resources/AssetResources.h"

namespace
{
EvolutionResult playbackFailure(const AssetResources &resources)
{
    return resources.firstAssetDataError() == AssetData::BundleError::None
        ? EvolutionResult::Failed : EvolutionResult::FatalFailure;
}
}

EvolutionController::EvolutionController(Pet &petRef,
                                         AnimationController &animationsRef,
                                         AppearanceLoader &appearanceLoaderRef,
                                         AssetResources &resourcesRef, EvolutionHost &hostRef)
    : pet(petRef), animations(animationsRef),
      appearanceLoader(appearanceLoaderRef), resources(resourcesRef), host(hostRef)
{
}

EvolutionResult EvolutionController::check(bool pendingAction)
{
    if (isActive())
        return EvolutionResult::InProgress;

    target = {};
    const EvolutionLookupResult result = appearanceLoader.findEvolutionTarget(pet.statSnapshot(), target);
    if (result == EvolutionLookupResult::LoadFailed)
    {
        resources.recordAssetDataErrorResource(appearanceLoader.firstAssetDataErrorResource());
        return EvolutionResult::FatalFailure;
    }
    if (result != EvolutionLookupResult::Found || target.speciesSlot == pet.speciesSlot())
        return EvolutionResult::NoChange;

    fromPendingAction = pendingAction;
    if (target.evolutionMode == EvolutionAnimationMode::Disabled) return commitTarget();
    if (animations.hasAnimation(target.sourceEvolutionAnimation))
    {
        phase = Phase::Source;
        if (play(target.sourceEvolutionAnimation, target.sourceEvolutionPlaybackCount))
            return EvolutionResult::InProgress;
    }
    cancel();
    return playbackFailure(resources);
}

bool EvolutionController::play(AssetData::AnimationRef reference, uint8_t count)
{
    const Animation segment = Animation::complete(reference, count, FirmwarePlaybackRole::Evolution);
    return animations.replace(AnimationSequence(&segment, 1)) == PlaybackResult::Accepted;
}

AppearanceChangeResult EvolutionController::enterTarget()
{
    if (!fromPendingAction) return host.enterSpecies(target.speciesSlot, target.outfitSlot);

    const PersistedPetState before = pet.persistentState();
    pet.setPendingActionOutcome(UINT8_MAX);
    const auto result = host.enterSpecies(target.speciesSlot, target.outfitSlot);
    if (result != AppearanceChangeResult::Applied) pet.restoreState(before);
    return result;
}

EvolutionResult EvolutionController::commitTarget()
{
    const auto result = enterTarget();
    if (result != AppearanceChangeResult::Applied)
    {
        cancel();
        return result == AppearanceChangeResult::ConfigurationFailed
            ? EvolutionResult::FatalFailure : EvolutionResult::Failed;
    }
    // Entry may cancel evolution on death. Only an active source has a next segment.
    if (phase == Phase::Source && target.targetEvolutionAnimation.valid())
    {
        if (play(target.targetEvolutionAnimation, target.targetEvolutionPlaybackCount))
        {
            phase = Phase::Target;
            return EvolutionResult::InProgress;
        }
        finish();
        return playbackFailure(resources);
    }
    return finish();
}

EvolutionResult EvolutionController::update(PlaybackResult result)
{
    if (!isActive()) return EvolutionResult::NoChange;
    if (result == PlaybackResult::PlaybackFailed)
    {
        animations.cancelAll();
        const auto failure = playbackFailure(resources);
        // The target is already saved. A transient frame failure returns to its idle.
        if (phase == Phase::Target && failure == EvolutionResult::Failed) return finish();
        cancel();
        return failure;
    }
    if (result != PlaybackResult::Accepted || animations.isBusy()) return EvolutionResult::InProgress;
    return phase == Phase::Source ? commitTarget() : finish();
}

EvolutionResult EvolutionController::finish()
{
    host.refreshBaseAnimation();
    cancel();
    return EvolutionResult::Completed;
}
