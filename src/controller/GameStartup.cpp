#include "resources/AssetResources.h"
#include "controller/Game.h"

#include "animation/AnimationController.h"
#include "controller/CommandController.h"
#include "display/LayoutRenderer.h"
#if ENABLE_APPEARANCE_SELECTION
#include "appearance/AppearanceSelectionController.h"
#endif
#include "pet/PetBehaviorRuntime.h"
#include "pet/Pet.h"
#include "display/Renderer.h"
#include "common/AppProfile.h"
#if ENABLE_COLLECTION_CATALOG
#include "collection/CollectionCatalog.h"
#endif

bool Game::setup_game()
{
    prepare_game();
    return finish_setup_game();
}

bool Game::prepare_game()
{
    if (flow.is(AppStage::FatalError))
        return false;
    initialized = false;
    cheatEvolutionPending = false;
    if (!petSession.prepare(runtime, petBehaviorRuntime))
    {
        enterFatalState();
        return false;
    }
    cancelForeground();
    commands.resetSelection();
    layout.begin();
    dirtySelect = true;
    pendingFirstStartCompletion = false;
    petClock.stop();

    animations.setup(petBehaviorRuntime.baseAnimation());
    refreshBaseAnimation(true);
    if (flow.is(AppStage::FatalError)) return false;
#if ENABLE_DEATH
    deathPresented = false;
#endif

    return true;
}

bool Game::finish_setup_game(void (*backgroundReady)())
{
    const PetSession::State preparationState = petSession.state();
    const bool runtimeFailed = preparationState != PetSession::State::Ready &&
        preparationState != PetSession::State::NotPrepared &&
        preparationState != PetSession::State::PetStateFailed;
    if (preparationState != PetSession::State::Ready)
    {
        enterFatalState();
        const char *resource = "startup";
        if (preparationState == PetSession::State::RestoredAppearanceFailed)
            resource = "saved outfit";
        else if (runtimeFailed)
            resource = "runtime.bin";
        else if (preparationState == PetSession::State::PetStateFailed)
            resource = "pet state";
#if ENABLE_STARTUP_ERROR_DETAIL
        renderer.showStartupResourceError(
            resource, preparationState == PetSession::State::NotPrepared
                          ? "prepare game" : petSession.errorStage());
#else
        // Only runtime preparation failures carry a more specific SD resource.
        // Preserve the distinct pet-state and unprepared diagnostics.
        if (runtimeFailed)
        {
            const char *recordedResource = resources.firstAssetDataErrorResource();
            if (recordedResource != nullptr && recordedResource[0] != '\0')
                resource = recordedResource;
        }
        renderer.showResourceError(resource);
#endif
        return false;
    }

    // Session readiness cannot recover a Game that failed after preparation.
    if (flow.is(AppStage::FatalError))
    {
        renderer.showResourceError();
        return false;
    }

    layout.setCommandsVisible(!pet.isDead());
    if (!layout.syncPlayback(pet.statSnapshot(), backgroundReady) || resources.firstAssetDataError() != AssetData::BundleError::None)
    {
        enterRuntimeFatal();
        return false;
    }

    initialized = true;
    if (enterDeathIfNeeded()) return !flow.is(AppStage::FatalError);
#if ENABLE_STAT_EVENTS
    if (isRoundComplete())
    {
        redrawStatEvents();
        return true;
    }
#endif
    enterCommand();
    petClock.reset(latestRtcSeconds);
    return true;
}

bool Game::resetPet()
{
    if (petSession.state() != PetSession::State::Ready || flow.is(AppStage::FatalError))
        return false;
    const bool wasDead = pet.isDead();
    initialized = false;
#if ENABLE_COLLECTION_CATALOG
    collectionCatalog.exit();
    if (flow.is(AppStage::Collection)) enterCommand();
#endif
    cheatEvolutionPending = false;
    evolutionPhase = EvolutionPhase::Idle;
    flow.resume(AppOverlay::Evolution);
    pendingFirstStartCompletion = false;
    const AppearanceChangeResult resetResult = petSession.reset(runtime, petBehaviorRuntime);
    if (resetResult != AppearanceChangeResult::Applied)
    {
        if (resetResult == AppearanceChangeResult::ConfigurationFailed ||
            resetResult == AppearanceChangeResult::UnlockFailed)
            enterRuntimeFatal();
        else
        {
            initialized = true;
            if (wasDead)
            {
                refreshBaseAnimation();
                animations.requestFullRedraw();
#if ENABLE_DEATH
                deathSaveRetryAt = millis();
#endif
            }
            renderer.showResourceError("pet state");
        }
        return false;
    }
#if ENABLE_DEATH
    deathPresented = deathSavePending = false;
#endif
    petSaves.resetTransientState();
    commands.resetSelection();
    layout.setCommandsVisible(true);
#if ENABLE_COLLECTION_CATALOG
    collectionSavePending = false;
#endif
    cancelForeground();
    refreshBaseAnimation();
    if (flow.is(AppStage::FatalError)) return false;
    animations.requestFullRedraw();
    // startStartupAnimation() deliberately rejects calls before the game is
    // ready.  A left+right reset must therefore re-enable the game before it
    // queues FirstStart.
    initialized = true;
    petClock.reset(latestRtcSeconds);
    startStartupAnimation();
    return initialized;
}

#if ENABLE_APPEARANCE_SELECTION
void Game::confirmStartupSpecies()
{
    const auto previous = pet.persistentState();
    const auto &choice = appearanceSelection.startupChoice();
    const auto result = petSession.changeSpecies(choice.speciesSlot, choice.outfitSlot,
                                                  PetSession::SpeciesChange::StartupSelection);
    if (result != AppearanceChangeResult::Applied)
    {
        pet.restoreState(previous);
        if (result != AppearanceChangeResult::SaveFailed ||
            !configureActiveAppearance(pet.speciesSlot(), pet.outfitSlot()))
        {
            enterRuntimeFatal();
            return;
        }
        layout.setCommandsVisible(false);
        renderer.showResourceError("pet state");
        appearanceSelection.requestFullRedraw();
        return;
    }
    appearanceSelection.exit();
    layout.setCommandsVisible(true);
    if (enterDeathIfNeeded()) return;
    refreshBaseAnimation();
    animations.requestFullRedraw();
#if ENABLE_STARTUP_ANIMATION
    if (animations.hasAnimation(FirmwarePlaybackRole::Start))
    {
        flow.enter(AppStage::Startup);
        Animation start(FirmwarePlaybackRole::Start,
                        max(startupSegmentMs, animations.playbackDuration(FirmwarePlaybackRole::Start)), true);
        if (animations.replace(AnimationSequence(&start, 1)) != PlaybackResult::Accepted)
            enterRuntimeFatal();
        return;
    }
#endif
    finishStartup();
}
#endif

bool Game::startStartupAnimation()
{
    if (isRoundComplete()) return false;
    if (pet.isDead()) return false;
    if (!initialized)
        return false;
    if (flow.deferStartupForBattery()) return false;
    if (flow.is(AppStage::FatalError)) return false;
    cancelForeground();
    return beginStartupAnimation();
}

bool Game::beginStartupAnimation()
{
#if PLAY_BACKGROUND_MUSIC
    animations.pauseBackground();
#endif
#if ENABLE_STARTUP_ANIMATION
    const bool hasIntro = animations.hasAnimation(FirmwarePlaybackRole::StartIntro);
    const bool hasSpeciesStart = animations.hasAnimation(FirmwarePlaybackRole::Start)
#if ENABLE_APPEARANCE_SELECTION
        && (!runtime.startupSpeciesCount || pet.isFirstLaunchComplete())
#endif
        ;
    const bool needsFirstStart = ENABLE_FIRST_START_ANIMATION && !pet.isFirstStartCompleted();
    const bool hasFirstStart = animations.hasAnimation(FirmwarePlaybackRole::FirstStart);
    if (needsFirstStart && !hasFirstStart)
    {
        enterRuntimeFatal();
        return false;
    }
    if (!hasIntro && !hasSpeciesStart && !needsFirstStart)
    {
        return finishStartup();
    }

    flow.enter(AppStage::Startup);
    pendingFirstStartCompletion = needsFirstStart;
    Animation sequence[3];
    uint8_t sequenceCount = 0;
    const FirmwarePlaybackRole roles[] = {FirmwarePlaybackRole::StartIntro, FirmwarePlaybackRole::FirstStart,
                                          FirmwarePlaybackRole::Start};
    const bool included[] = {hasIntro, needsFirstStart, hasSpeciesStart};
    for (uint8_t i = 0; i < 3; ++i)
    {
        if (!included[i]) continue;
        const auto role = roles[i];
        const unsigned long duration = animations.playbackDuration(role);
        sequence[sequenceCount++] = Animation(role, max(startupSegmentMs, duration), true);
    }

    if (animations.replace(AnimationSequence(sequence, sequenceCount)) !=
        PlaybackResult::Accepted)
    {
        enterRuntimeFatal();
        return false;
    }
    return true;
#else
    return finishStartup();
#endif
}

bool Game::finishStartup()
{
#if ENABLE_APPEARANCE_SELECTION
    if (runtime.startupSpeciesCount && !pet.isFirstLaunchComplete())
    {
        if (!appearanceSelection.startSpecies(runtime.startupSpecies, runtime.startupSpeciesCount))
        {
            enterRuntimeFatal();
            return false;
        }
        layout.setCommandsVisible(false);
        petClock.reset(latestRtcSeconds);
        petClock.stop();
        flow.enter(AppStage::Appearance);
        dirtySelect = false;
        return true;
    }
#endif
    enterCommand();
#if ENABLE_EVENT_LINKS
    const uint16_t startup = runtime.statEvents.startupActionPlusOne;
    if (startup && !pet.startupActionStarted())
    {
        runStartupStep(static_cast<uint8_t>(startup - 1), true);
        return true;
    }
#endif
    return false;
}

#if ENABLE_EVENT_LINKS
void Game::runStartupStep(uint8_t action, bool first)
{
    // executeAction persists effects (or the pending playback) together with this cursor.
    if (first) pet.markStartupActionStarted();
    else pet.advanceStartupCursor();
    petSaves.setStartupStep(true);
    const auto result = executeCommand({CommandResultKind::UserAction, action});
    const bool failed = result == PetBehaviorActionResult::ResourceReadFailed ||
                        (result == PetBehaviorActionResult::Rejected && !saveNow());
    petSaves.setStartupStep(false);
    if (failed)
    {
        pet.undoStartupStep(first);
        enterRuntimeFatal();
    }
}
#endif

void Game::completeFirstStartIfReady(const PlaybackTickResult &playbackResult)
{
#if ENABLE_FIRST_START_ANIMATION
    if (!pendingFirstStartCompletion)
        return;

    if (playbackResult.result == PlaybackResult::PlaybackFailed &&
        playbackResult.playbackRole == FirmwarePlaybackRole::FirstStart)
    {
        enterRuntimeFatal();
        return;
    }

    if (animations.hasAnimationPending(FirmwarePlaybackRole::FirstStart))
        return;

    pendingFirstStartCompletion = false;

    pet.markFirstStartCompleted();
    if (petSaves.requestSave() == PetSaveResult::Failed)
        pet.resetFirstStartCompleted();
#endif
#if !ENABLE_FIRST_START_ANIMATION
    (void)playbackResult;
#endif
}
