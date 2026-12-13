#include "controller/Game.h"

#if ENABLE_STAT_EVENTS
#include "animation/AnimationController.h"
#include "display/Renderer.h"
#include "collection/CollectionGameEvent.h"
#include "pet/Pet.h"
#include "pet/PetBehaviorRuntime.h"
#include "resources/AssetResources.h"

namespace
{
bool wouldDie(const PetBehaviorConfig &config, const PetStatSnapshot &values)
{
#if ENABLE_DEATH
    if (config.deathEnabled)
        for (uint8_t slot = 0; slot < kPetCustomStatCount; ++slot)
            if ((config.deathStatMask & (1U << slot)) && values.customStats[slot] == 0) return true;
#else
    (void)config;
    (void)values;
#endif
    return false;
}
}

bool Game::isRoundComplete() const
{
    return statEventsActive() && pet.isRoundComplete();
}

bool Game::settleStatMutation(const PetStatSnapshot &after, uint8_t actionSlot, bool daily)
{
    const PersistedPetState previous = pet.persistentState();
    const PetStatSnapshot before = pet.statSnapshot();
    if (pet.isRoundComplete()) return false;
    PetStatEventResult events = {};
    // User Actions already give their immediate death condition precedence in Web.
    events.values = after;
#if ENABLE_EVENT_LINKS
    if (runtime.statEvents.linkCount && actionSlot < kDeniedAction && !wouldDie(runtime.behavior, after)
        && !applyActionBranch(resources.sdCard(), runtime.statEvents, runtime.behavior, actionSlot, events))
        return false;
    const auto settled = events.values;
    const bool skip = events.branchTerminal || (actionSlot >= kDeniedAction && actionSlot != UINT8_MAX);
#else
    const auto &settled = after;
    constexpr bool skip = false;
#endif
    if (!skip && !(actionSlot != UINT8_MAX && wouldDie(runtime.behavior, settled)) &&
        !settleStatEvents(resources.sdCard(), runtime.statEvents, runtime.behavior, before, settled, events))
    {
        resources.recordAssetDataErrorResource("runtime.bin");
        return false;
    }
#if ENABLE_EVENT_LINKS
    if (runtime.statEvents.linkCount && !events.terminal && !wouldDie(runtime.behavior, events.values))
    {
        if (!settleEventLinks(resources.sdCard(), runtime.statEvents, runtime.behavior, before, events,
                              actionSlot, daily, optionIndex)) return false;
        if (actionSlot >= kDeniedAction) actionSlot = UINT8_MAX;
    }
#endif
    if (events.pageCount > sizeof(events.pages) / sizeof(events.pages[0]) - statEventPageCount)
        return false;

    if (!pet.commitStatSnapshot(events.values, kPetCustomStatCount)) return false;
#if ENABLE_EVENT_LINKS
    pet.setProgress(events.values.journey);
#endif
    if (runtime.statEvents.persistentStatEvents) pet.setActiveStatEvent(events.values.activeStatEvent);
#if ENABLE_COLLECTION_CATALOG
    for (uint8_t index = 0; index < runtime.behavior.trackedActionCount; ++index)
        if (runtime.behavior.trackedActions[index] == actionSlot)
        {
            pet.incrementActionCount(index);
            break;
        }
#else
    (void)actionSlot;
#endif
    if (events.terminal && !pet.isDead()) pet.completeRound();

    AppearanceSelection target = {};
    bool ready = true;
    bool activatedTarget = false;
    bool evaluate = daily;
#if ENABLE_EVENT_LINKS
    evaluate = (daily || events.values.requestedRoute != UINT16_MAX) && !pet.progress().options;
#endif
    if (!pet.isDead() && !pet.isRoundComplete() && evaluate)
    {
        const auto evolutionResult = appearanceLoader.findEvolutionTarget(events.values, target);
        if (evolutionResult == EvolutionLookupResult::LoadFailed)
        {
            resources.recordAssetDataErrorResource(appearanceLoader.firstAssetDataErrorResource());
            ready = false;
        }
        else if (evolutionResult == EvolutionLookupResult::Found && target.speciesSlot != before.speciesSlot)
        {
            activatedTarget = true;
            ready = configureActiveAppearance(target.speciesSlot, target.outfitSlot) &&
                pet.setSpeciesSlot(target.speciesSlot) && pet.setOutfitSlot(target.outfitSlot);
#if ENABLE_SHOP
            bool changed = false;
            if (ready) ready = shop.arrive(changed);
#endif
        }
        else target = {};
    }
    if (ready && !pet.isDead()) ready = petSession.resolveOutfitUnlocks(activatedTarget);
#if ENABLE_COLLECTION_GAME_EVENTS
    if (ready) ready = recordCollectionGameEvent(resources.sdCard(), runtime.table, pet, previous,
                                                 CollectionGameEvent::StatTransition);
#endif
    if (ready) ready = persistPetMutation(false);
    if (!ready)
    {
        pet.restoreState(previous);
        if (activatedTarget && !configureActiveAppearance(before.speciesSlot, before.outfitSlot))
            enterRuntimeFatal();
        return false;
    }

    if (!pet.isDead())
    {
#if ENABLE_GUESS_GAME
        if (events.terminal && flow.isMinigame())
            resetMinigames();
#endif
        for (uint8_t index = 0; index < events.pageCount; ++index)
            statEventPages[statEventPageCount++] = events.pages[index];
        committedEvolution = target;
        refreshBaseAnimation();
    }
    return true;
}

bool Game::redrawStatEvents()
{
    if (statEventPresentation.address)
    {
        if (!renderer.ShowAnimationFrame({0, 0, statEventPresentation.animationId()}, 0,
                                         statEventPresentation.frameIndex() + 1, 0, 0, 12, 128, 160))
            enterRuntimeFatal();
        return true;
    }
    if (!isRoundComplete() || statEventPageCount) return false;
    renderer.showRoundComplete();
    dirtySelect = false;
    return true;
}

#if ENABLE_EVENT_LINKS
bool Game::showOption()
{
    showingOptions = true;
    statEventPageStarted = millis();
    return readChoicePage(resources.sdCard(), runtime.statEvents, pet.progress().firstOption + optionIndex,
                          optionFrame, statEventPresentation) && redrawStatEvents();
}
#endif

bool Game::presentStatEvents(unsigned long now)
{
#if ENABLE_EVENT_LINKS
    if (showingOptions)
    {
        if (now - statEventPageStarted >= statEventPresentation.durationMs)
        {
            ++optionFrame;
            if (!showOption()) enterRuntimeFatal();
        }
        return true;
    }
#endif
    const bool presenting = hasQueuedStatEvents() || isRoundComplete();
    if (presenting && animations->hasFinitePlayback())
    {
        handlePlaybackResult(tickPlayback(now).result);
        return true;
    }
    if (statEventPresentation.address)
    {
        if (now - statEventPageStarted < statEventPresentation.durationMs) return true;
        statEventPresentation = {};
        ++statEventPage;
    }
    if (statEventPage < statEventPageCount)
    {
#if ENABLE_EVENT_LINKS && ENABLE_DEATH
        if (statEventPages[statEventPage] == kDeathPage)
        {
            ++statEventPage;
            if (runtime.behavior.deathAnimation.valid())
            {
                Animation step = Animation::complete(runtime.behavior.deathAnimation);
                if (animations->replace(AnimationSequence(&step, 1)) != PlaybackResult::Accepted)
                    enterRuntimeFatal();
            }
            return true;
        }
#endif
        if (!readStatEventPage(resources.sdCard(), runtime.statEvents, statEventPages[statEventPage],
                               statEventPresentation))
        {
            resources.recordAssetDataErrorResource("runtime.bin");
            enterRuntimeFatal();
        }
        else
        {
            statEventPageStarted = now;
            redrawStatEvents();
        }
        return true;
    }

    if (statEventPageCount)
    {
        statEventPageCount = statEventPage = 0;
        animations->requestFullRedraw();
        dirtySelect = true;
    }
    if (isRoundComplete())
    {
        if (dirtySelect)
        {
            renderer.showRoundComplete();
            dirtySelect = false;
        }
        return true;
    }
    if (committedEvolution.speciesSlot)
    {
        const auto target = committedEvolution;
        committedEvolution = {};
        Animation sequence[2];
        uint8_t count = 0;
        if (target.sourceEvolutionAnimation.valid())
            sequence[count++] = Animation::complete(target.sourceEvolutionAnimation, target.sourceEvolutionPlaybackCount);
        if (target.targetEvolutionAnimation.valid())
            sequence[count++] = Animation::complete(target.targetEvolutionAnimation, target.targetEvolutionPlaybackCount);
        if (count)
        {
            if (animations->replace(AnimationSequence(sequence, count)) == PlaybackResult::Accepted)
            {
                playingCommittedEvolution = true;
                flow.suspend(AppOverlay::Evolution);
            }
            else renderer.showResourceError();
        }
        animations->requestFullRedraw();
    }
    if (presenting) synchronizePlaybackClock();
    return false;
}

void Game::clearStatEventPresentation()
{
    statEventPageCount = statEventPage = 0;
    statEventPresentation = {};
#if ENABLE_EVENT_LINKS
    showingOptions = false;
    optionIndex = optionFrame = 0;
#endif
    committedEvolution = {};
    playingCommittedEvolution = false;
}
#endif
