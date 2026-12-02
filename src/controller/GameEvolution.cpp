#include "controller/Game.h"
#include "animation/AnimationController.h"
#include "resources/AssetResources.h"

Game::EvolutionResult Game::evolutionPlaybackFailure() const
{
    return resources.firstAssetDataError() == AssetData::BundleError::None ? EvolutionResult::Failed : EvolutionResult::FatalFailure;
}

Game::EvolutionResult Game::beginEvolution(bool pendingAction)
{
    if (evolutionPhase != EvolutionPhase::Idle)
        return EvolutionResult::InProgress;

    evolutionTarget = {};
    const EvolutionLookupResult result = appearanceLoader.findEvolutionTarget(pet.statSnapshot(), evolutionTarget);
    if (result == EvolutionLookupResult::LoadFailed)
    {
        resources.recordAssetDataErrorResource(appearanceLoader.firstAssetDataErrorResource());
        return EvolutionResult::FatalFailure;
    }
    if (result != EvolutionLookupResult::Found || evolutionTarget.speciesSlot == pet.speciesSlot())
        return EvolutionResult::NoChange;

    evolutionFromAction = pendingAction;
    if (evolutionTarget.evolutionMode == EvolutionAnimationMode::Disabled) return commitEvolution();
    if (animations->hasAnimation(evolutionTarget.sourceEvolutionAnimation))
    {
        evolutionPhase = EvolutionPhase::Source;
        if (playEvolution(evolutionTarget.sourceEvolutionAnimation, evolutionTarget.sourceEvolutionPlaybackCount))
            return EvolutionResult::InProgress;
    }
    evolutionPhase = EvolutionPhase::Idle;
    return evolutionPlaybackFailure();
}

bool Game::playEvolution(AssetData::AnimationRef reference, uint8_t count)
{
    const Animation segment = Animation::complete(reference, count, FirmwarePlaybackRole::Evolution);
    return animations->replace(AnimationSequence(&segment, 1)) == PlaybackResult::Accepted;
}

Game::EvolutionResult Game::commitEvolution(bool playTarget)
{
    const auto result = evolutionFromAction
        ? commitPendingSpecies(evolutionTarget.speciesSlot, evolutionTarget.outfitSlot)
        : enterSpecies(evolutionTarget.speciesSlot, evolutionTarget.outfitSlot);
    if (result != AppearanceChangeResult::Applied)
    {
        evolutionPhase = EvolutionPhase::Idle;
        return result == AppearanceChangeResult::ConfigurationFailed
            ? EvolutionResult::FatalFailure : EvolutionResult::Failed;
    }
    // Entry may cancel evolution on death. Only an active source has a next segment.
    if (playTarget && evolutionPhase == EvolutionPhase::Source && evolutionTarget.targetEvolutionAnimation.valid())
    {
        if (playEvolution(evolutionTarget.targetEvolutionAnimation, evolutionTarget.targetEvolutionPlaybackCount))
        {
            evolutionPhase = EvolutionPhase::Target;
            return EvolutionResult::InProgress;
        }
        finishEvolution();
        return evolutionPlaybackFailure();
    }
    return finishEvolution();
}

Game::EvolutionResult Game::updateEvolution(PlaybackResult result)
{
    if (evolutionPhase == EvolutionPhase::Idle) return EvolutionResult::NoChange;
    if (result == PlaybackResult::PlaybackFailed)
    {
        animations->cancelAll();
        const auto failure = evolutionPlaybackFailure();
        // The target is already saved. A transient frame failure returns to its idle.
        if (evolutionPhase == EvolutionPhase::Target && failure == EvolutionResult::Failed) return finishEvolution();
        evolutionPhase = EvolutionPhase::Idle;
        return failure;
    }
    if (result != PlaybackResult::Accepted || animations->isBusy()) return EvolutionResult::InProgress;
    return evolutionPhase == EvolutionPhase::Source ? commitEvolution() : finishEvolution();
}

Game::EvolutionResult Game::finishEvolution()
{
    refreshBaseAnimation();
    evolutionPhase = EvolutionPhase::Idle;
    return EvolutionResult::Completed;
}
