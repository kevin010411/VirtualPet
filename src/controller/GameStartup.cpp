#include "resources/AssetResources.h"
#include "controller/Game.h"
#include "pet/Pet.h"
#include "display/Renderer.h"

bool Game::setup_game() {
    prepare_game();
    return finish_setup_game();
}

bool Game::prepare_game() {
    if (flow.is(AppStage::FatalError)) return false;
    initialized = false;
    cheatEvolutionPending = false;
    if (!petSession.prepare(runtime, petBehaviorRuntime)) {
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

bool Game::finish_setup_game(void (*backgroundReady)()) {
    const PetSession::State preparationState = petSession.state();
    const bool runtimeFailed = preparationState != PetSession::State::Ready &&
        preparationState != PetSession::State::NotPrepared &&
        preparationState != PetSession::State::PetStateFailed;
    if (preparationState != PetSession::State::Ready) {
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
        if (runtimeFailed) {
            const char *recordedResource = resources.firstAssetDataErrorResource();
            if (recordedResource != nullptr && recordedResource[0] != '\0')
                resource = recordedResource;
        }
        renderer.showResourceError(resource);
#endif
        return false;
    }

    // Session readiness cannot recover a Game that failed after preparation.
    if (flow.is(AppStage::FatalError)) {
        renderer.showResourceError();
        return false;
    }

    layout.setCommandsVisible(!pet.isDead());
    if (!layout.syncPlayback(pet.statSnapshot(), backgroundReady) || resources.firstAssetDataError() != AssetData::BundleError::None) {
        enterRuntimeFatal();
        return false;
    }

    initialized = true;
    if (enterDeathIfNeeded()) return !flow.is(AppStage::FatalError);
#if ENABLE_STAT_EVENTS
    if (isRoundComplete()) {
        redrawStatEvents();
        return true;
    }
#endif
    enterCommand();
    petClock.reset(latestRtcSeconds);
    return true;
}

bool Game::resetPet() {
    if (petSession.state() != PetSession::State::Ready || flow.is(AppStage::FatalError)) return false;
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
    if (resetResult != AppearanceChangeResult::Applied) {
        if (resetResult == AppearanceChangeResult::ConfigurationFailed ||
            resetResult == AppearanceChangeResult::UnlockFailed)
            enterRuntimeFatal();
        else {
            initialized = true;
            if (wasDead) {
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
void Game::confirmStartupSpecies() {
    const auto previous = pet.persistentState();
    const auto &choice = appearanceSelection.startupChoice();
    const auto result = petSession.changeSpecies(choice.speciesSlot, choice.outfitSlot,
                                                  PetSession::SpeciesChange::StartupSelection);
    if (result != AppearanceChangeResult::Applied) {
        pet.restoreState(previous);
        if (result != AppearanceChangeResult::SaveFailed ||
            !configureActiveAppearance(pet.speciesSlot(), pet.outfitSlot())) {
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
    if (animations.hasAnimation(FirmwarePlaybackRole::Start)) {
        const Animation start = startupSegment(FirmwarePlaybackRole::Start);
        playStartup(&start, 1);
        return;
    }
#endif
    finishStartup();
}
#endif

#if ENABLE_STARTUP_ANIMATION
Animation Game::startupSegment(FirmwarePlaybackRole role) const {
    const auto duration = animations.playbackDuration(role);
    return Animation(role, max(2000UL, duration), true);
}

bool Game::playStartup(const Animation *sequence, uint8_t count) {
    flow.enter(AppStage::Startup);
    if (animations.replace(AnimationSequence(sequence, count)) == PlaybackResult::Accepted) return true;
    enterRuntimeFatal();
    return false;
}
#endif

bool Game::startStartupAnimation() {
    if (isRoundComplete() || pet.isDead() || !initialized ||
        flow.deferStartupForBattery() || flow.is(AppStage::FatalError)) return false;
    cancelForeground();
    return beginStartupAnimation();
}

bool Game::beginStartupAnimation() {
#if PLAY_BACKGROUND_MUSIC
    animations.pauseBackground();
#endif
#if ENABLE_STARTUP_ANIMATION
    using Role = FirmwarePlaybackRole;
    const bool intro = animations.hasAnimation(Role::StartIntro);
    const bool start = animations.hasAnimation(Role::Start) && !needsStartupSpecies();
    const bool first = ENABLE_FIRST_START_ANIMATION && !pet.isFirstStartCompleted();
    const bool hasFirst = animations.hasAnimation(Role::FirstStart);
    if (first && !hasFirst) {
        enterRuntimeFatal();
        return false;
    }
    if (!intro && !first && !start) return finishStartup();

    pendingFirstStartCompletion = first;
    Animation sequence[3];
    uint8_t count = 0;
    if (intro) sequence[count++] = startupSegment(Role::StartIntro);
    if (first) sequence[count++] = startupSegment(Role::FirstStart);
    if (start) sequence[count++] = startupSegment(Role::Start);
    return playStartup(sequence, count);
#else
    return finishStartup();
#endif
}

bool Game::finishStartup() {
#if ENABLE_APPEARANCE_SELECTION
    if (needsStartupSpecies()) {
        if (!appearanceSelection.startSpecies(runtime.startupSpecies, runtime.startupSpeciesCount)) {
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
    if (startup && !pet.startupActionStarted()) {
        runStartupStep(static_cast<uint8_t>(startup - 1), true);
        return true;
    }
#endif
    return false;
}

#if ENABLE_EVENT_LINKS
// Resolve one persisted checkpoint per tick, before advancing playback.
bool Game::resumeLinkedEvent() {
    if (runtime.statEvents.linkCount && flow.is(AppStage::Command) && !isRoundComplete()
        && !animations.hasFinitePlayback() && !playingCommittedEvolution) {
        if (pet.progress().options) {
            if (!showOption()) enterRuntimeFatal();
            return true;
        }
        if (pet.startupActionStarted() && pet.startupCursor() < runtime.statEvents.startupFollowing &&
            !pet.progress().dayDue) {
            uint8_t action;
            if (!readStartupAction(resources.sdCard(), runtime.statEvents, pet.startupCursor(), action))
                enterRuntimeFatal();
            else
                runStartupStep(action, false);
            return true;
        }
        if (pet.progress().dayDue || !pet.progress().entered) {
            if (!(pet.progress().dayDue ? petBehaviorRuntime.advancePetDay() :
                  settleStatMutation({pet.statSnapshot(), kEnterPhase, false}))) enterRuntimeFatal();
            return true;
        }
    }
    return false;
}

void Game::runStartupStep(uint8_t action, bool first) {
    // executeAction persists effects (or the pending playback) together with this cursor.
    if (first) pet.markStartupActionStarted();
    else pet.advanceStartupCursor();
    petSaves.setStartupStep(true);
    const auto result = executeCommand({CommandResultKind::UserAction, action});
    const bool failed = result == PetBehaviorActionResult::ResourceReadFailed ||
                        (result == PetBehaviorActionResult::Rejected && !saveNow());
    petSaves.setStartupStep(false);
    if (failed) {
        pet.undoStartupStep(first);
        enterRuntimeFatal();
    }
}
#endif

void Game::completeFirstStartIfReady(const PlaybackTickResult &playbackResult) {
#if ENABLE_FIRST_START_ANIMATION
    if (!pendingFirstStartCompletion) return;

    if (playbackResult.result == PlaybackResult::PlaybackFailed &&
        playbackResult.playbackRole == FirmwarePlaybackRole::FirstStart) {
        enterRuntimeFatal();
        return;
    }

    if (animations.hasAnimationPending(FirmwarePlaybackRole::FirstStart)) return;

    pendingFirstStartCompletion = false;

    pet.markFirstStartCompleted();
    if (petSaves.requestSave() == PetSaveResult::Failed)
        pet.resetFirstStartCompleted();
#else
    (void)playbackResult;
#endif
}
