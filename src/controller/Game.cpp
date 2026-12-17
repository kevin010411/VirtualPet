#include "resources/AssetResources.h"
#include "resources/RuntimeTableBehavior.h"
#include "controller/Game.h"

#include "animation/AnimationController.h"
#include "controller/CommandController.h"
#include "display/LayoutRenderer.h"
#if ENABLE_APPEARANCE_SELECTION
#include "appearance/AppearanceSelectionController.h"
#endif
#include "pet/PetSaveController.h"
#include "pet/PetBehaviorRuntime.h"
#include "pet/Pet.h"
#include "display/Renderer.h"
#include "pet/PetStorage.h"
#include "common/AppProfile.h"
#if ENABLE_COLLECTION_CATALOG
#include "collection/CollectionCatalog.h"
#endif

Game::Game(Pet &petRef, PetStorage &petStorageRef, Renderer &rendererRef, AssetResources &resourcesRef, AppearanceLoader &appearanceLoaderRef)
    : pet(petRef),
      renderer(rendererRef),
      resources(resourcesRef),
      appearanceLoader(appearanceLoaderRef),
      petSaves(pet, petStorageRef, resources
#if ENABLE_SAVE_STATUS_DISPLAY
               , renderer.debugDisplay()
#endif
      ),
      animations(std::make_unique<AnimationController>(renderer, resources)),
      petBehaviorRuntime(std::make_unique<PetBehaviorRuntime>(runtime.behavior, pet, *animations, resources
#if ENABLE_COLLECTION_GAME_EVENTS
                                                            , runtime.table
#endif
                                                            )),
      petSession(pet, petSaves, petStorageRef, resources, appearanceLoader, *this),
      commands(std::make_unique<CommandController>()),
      layout(std::make_unique<LayoutRenderer>(renderer, resources, *commands))
#if ENABLE_PROJECT_MENUS
      , projectMenu(renderer, resources, runtime.table.assetManifest)
#endif
#if ENABLE_SHOP
      , shop(pet, petSaves, petSession, renderer, resources, runtime.behavior
#if ENABLE_COLLECTION_GAME_EVENTS
             , runtime.table
#endif
             )
#endif
#if ENABLE_COLLECTION_CATALOG
      , collectionCatalog(std::make_unique<CollectionCatalog>(pet, renderer, resources, runtime.table))
#endif
#if ENABLE_APPEARANCE_SELECTION
      ,
      appearanceSelection(std::make_unique<AppearanceSelectionController>(renderer, appearanceLoader, *layout))
#endif
#if ENABLE_GUESS_GAME || ENABLE_INSTRUCTION_RESPONSE || ENABLE_CAPTURE_GAME
      , games(std::make_unique<Minigames>())
#endif
{
}

Game::~Game()
    = default;

void Game::loop_game(bool confirmPending)
{
#if !ENABLE_CAPTURE_GAME && !ENABLE_INSTRUCTION_RESPONSE && !ENABLE_COMMAND_PREDICT && !ENABLE_GUESS_GAME
    (void)confirmPending;
#endif
    if (!initialized)
        return;

#if PLAY_BACKGROUND_MUSIC
    // Menus and games may skip the animation tick for many DMA periods.
    if (pet.isDead()) animations->pauseBackground();
    SequenceAudioPlatform::service();
#endif
    if (resources.firstAssetDataError() != AssetData::BundleError::None)
    {
        enterRuntimeFatal();
        return;
    }
    if (enterDeathIfNeeded())
    {
        retryDeathSave();
#if ENABLE_EVENT_LINKS
        if (statEventPageCount && presentStatEvents(millis())) return;
#endif
        handlePlaybackResult(tickPlayback(millis()).result);
        return;
    }
    if (flow.is(AppStage::Command) && continuePendingAction()) return;
    if (updateExclusiveForeground()) return;
#if ENABLE_EVENT_LINKS
    if (runtime.statEvents.linkCount && flow.is(AppStage::Command) && !isRoundComplete()
        && !animations->hasFinitePlayback() && !playingCommittedEvolution)
    {
        if (pet.progress().options)
        {
            if (!showOption()) enterRuntimeFatal();
            return;
        }
        if (startupSequenceActive && !pet.progress().dayDue)
        {
            uint8_t action;
            if (!readStartupAction(resources.sdCard(), runtime.statEvents, pet.startupCursor(), action))
                enterRuntimeFatal();
            else
            {
                pet.advanceStartupCursor();
                runStartupStep(action);
            }
            return;
        }
        if (pet.progress().dayDue || !pet.progress().entered)
        {
            if (!(pet.progress().dayDue ? petBehaviorRuntime->advancePetDay() :
                  settleStatMutation(pet.statSnapshot(), kEnterPhase, false))) enterRuntimeFatal();
            return;
        }
    }
#endif

    if (cheatEvolutionPending && !animations->isBusy() && flow.is(AppStage::Command))
    {
        cheatEvolutionPending = false;
        handleEvolution();
        if (flow.is(AppStage::FatalError))
            return;
    }

    const unsigned long now = millis();
    if (flow.is(AppStage::Startup) && !animations->isBusy())
    {
        finishStartup();
        if (!initialized) return;
    }

#if ENABLE_GUESS_GAME || ENABLE_COMMAND_PREDICT || ENABLE_INSTRUCTION_RESPONSE || ENABLE_CAPTURE_GAME
    if (flow.isMinigame())
    {
        const uint32_t previousDays = pet.stageDays();
        bool active = false;
#if ENABLE_GUESS_GAME
        if (flow.is(AppStage::Guess))
        {
            updateGuess();
            active = games->guess.phase != GuessPhase::Finished;
        }
#endif
#if ENABLE_COMMAND_PREDICT
        if (flow.is(AppStage::Predict)) active = animations->isBusy();
#endif
#if ENABLE_CAPTURE_GAME
        if (flow.is(AppStage::Capture)) games->capture.update(confirmPending);
#endif
#if ENABLE_INSTRUCTION_RESPONSE
        if (flow.is(AppStage::Instruction)) games->instruction.updateScreen(renderer, resources, runtime);
#endif
        cheatEvolutionPending |= pet.stageDays() != previousDays;
#if ENABLE_CAPTURE_GAME
        if (isCaptureActive()) return;
#endif
#if ENABLE_INSTRUCTION_RESPONSE
        uint32_t instructionMask = 0;
        uint8_t instructionCount = 0;
        if (flow.is(AppStage::Instruction) && games->instruction.consumeCompletion(instructionMask, instructionCount))
        {
            const uint32_t previousDays = pet.stageDays();
            // Consume before commit/save: a failed disk write must never replay arithmetic.
            if (!petBehaviorRuntime->applyInstructionResults(runtime.instruction, instructionMask, instructionCount, games->instruction.trainingMode()))
                renderer.showResourceError("pet state");
            else
            {
                cheatEvolutionPending |= pet.stageDays() != previousDays;
                settleMutation(Settlement::InstructionCompletion);
                if (pet.isDead()) return;
#if ENABLE_STAT_EVENTS
                if (presentStatEvents(millis())) return;
#endif
            }
        }
        if (capturesInstructionInput()) return;
#endif
        if (enterDeathIfNeeded()) return;
        if (!active)
        {
            if (!petSession.refreshUnlockState(false))
                renderer.showResourceError();
            enterCommand();
            layout->begin();
            animations->requestFullRedraw();
            dirtySelect = true;
            synchronizePlaybackClock();
        }
    }
#endif

    renderActiveFrame(now, false);
}

bool Game::continuePendingAction()
{
    if (pet.pendingActionOutcome() == UINT8_MAX)
        return false;

    uint8_t species = 0, outfit = 0;
    const auto progress = petBehaviorRuntime->continuePendingAction(species, outfit);
    if (progress == PendingActionProgress::Playing)
    {
        if (tickPlayback(millis()).result == PlaybackResult::PlaybackFailed)
            enterRuntimeFatal();
        return true;
    }
    if (progress == PendingActionProgress::Failed)
    {
        enterRuntimeFatal();
        return true;
    }
    if (progress == PendingActionProgress::CheckEvolution)
    {
        const EvolutionResult result = handleEvolution(true);
        if (result == EvolutionResult::NoChange)
        {
            const uint8_t pendingOutcome = pet.pendingActionOutcome();
            pet.setPendingActionOutcome(UINT8_MAX);
            if (petSaves.saveCollectionProgress(true, true) != PetSaveResult::Persisted)
            {
                pet.setPendingActionOutcome(pendingOutcome);
                enterRuntimeFatal();
                return true;
            }
            refreshBaseAnimation();
        }
        if (flow.is(AppStage::FatalError)) return true;
    }
    else if (progress == PendingActionProgress::Settled || progress == PendingActionProgress::DayAdvanced)
    {
        if (enterDeathIfNeeded(true)) return true;
#if ENABLE_DAILY_POST_PROCESSING
        if (progress == PendingActionProgress::DayAdvanced &&
            settleMutation(Settlement::DailyProgress) != EvolutionResult::NoChange) return true;
#endif
        if (!statEventsActive())
            refreshBaseAnimation();
    }
    else
    {
        if (commitPendingSpecies(species, outfit) != AppearanceChangeResult::Applied)
        {
            enterRuntimeFatal();
            return true;
        }
        cheatEvolutionPending = false;
        commands->resetSelection();
        refreshBaseAnimation();
    }
    requestFullRedraw();
    synchronizePlaybackClock();
    return true;
}

bool Game::configureActiveAppearance(uint8_t speciesSlot, uint8_t outfitSlot)
{
    char errorResource[20] = {};
    if (!loadRuntimeContract(resources.sdCard(), speciesSlot, outfitSlot,
                             runtime, errorResource, sizeof(errorResource)))
    {
        resources.recordAssetDataErrorResource(errorResource);
        return false;
    }
    return activateLoadedAppearance();
}

bool Game::activateLoadedAppearance()
{
    pet.configureDeath(runtime.behavior.deathEnabled, runtime.behavior.deathStatMask);
    if (!resources.configureBundle(runtime.table.assetManifest.bundleId))
    {
        return false;
    }

#if ENABLE_SHOP
    if (!shop.configure(runtime.shopEnabled, runtime.table.assetManifest.bundleId)) return false;
#endif
    appearanceLoader.configureRuntimeContract(runtime.table.assetManifest, runtime.behavior);
    animations->configureRuntimeContract(runtime.playback);
    petSaves.configureRuntimeContract(runtime.table);
    petBehaviorRuntime->setPersistence([](void *context, bool settleActionEffects) {
        return static_cast<Game *>(context)->persistPetMutation(settleActionEffects);
    }, this);
#if ENABLE_STAT_EVENTS
    if (statEventsActive())
    {
        petBehaviorRuntime->setStatEventSettlement([](void *context, const PetStatSnapshot &after, uint8_t actionSlot, bool daily) {
            return static_cast<Game *>(context)->settleStatMutation(after, actionSlot, daily);
        });
    }
    else
        petBehaviorRuntime->setStatEventSettlement(nullptr);
#endif
    commands->configure(runtime.buttons, runtime.layout);
    activeIdleButtonsOffset = 0;
    layout->configureRuntimeContract(runtime.layout, runtime.behavior, runtime.table.assetManifest.bundleId);
    return true;
}

AppearanceChangeResult Game::commitPendingSpecies(uint8_t species, uint8_t outfit)
{
    const auto previous = pet.persistentState();
    pet.setPendingActionOutcome(UINT8_MAX);
    const auto result = enterSpecies(species, outfit);
    if (result != AppearanceChangeResult::Applied) pet.restoreState(previous);
    return result;
}

AppearanceChangeResult Game::enterSpecies(uint8_t species, uint8_t outfit)
{
    const auto result = petSession.changeSpecies(species, outfit);
    enterDeathIfNeeded();
    return result;
}

bool Game::saveNow()
{
    return initialized && petSaves.requestSave() != PetSaveResult::Failed;
}

bool Game::startStartupAnimation()
{
    if (isRoundComplete()) return false;
    if (pet.isDead()) return false;
    if (!initialized)
        return false;
    if (flow.is(AppStage::Battery) || flow.is(AppStage::FatalError)) return false;
    cancelForeground();
    return beginStartupAnimation();
}

bool Game::audioActive() const
{
#if ENABLE_SEQUENCE_AUDIO
    return animations->audioActive();
#else
    return false;
#endif
}

bool Game::isCollectionCatalogActive() const
{
#if ENABLE_COLLECTION_CATALOG
    return flow.is(AppStage::Collection);
#else
    return false;
#endif
}

bool Game::persistPetMutation(bool resolveUnlocks)
{
    if (resolveUnlocks && !pet.isDead() && !petSession.resolveOutfitUnlocks(false)) return false;
    if (petSaves.saveCollectionProgress(true, true) != PetSaveResult::Persisted) return false;
#if ENABLE_COLLECTION_CATALOG
    collectionSavePending = false;
#endif
    return true;
}

#if ENABLE_COLLECTION_CATALOG
bool Game::finishCollectionSave(PetSaveResult result)
{
    if (result == PetSaveResult::Failed)
    {
        // A failed commit keeps pending progress for the next complete mutation.
        // Contract failure remains terminal, distinct from storage failure.
        collectionSavePending = true;
        if (resources.firstAssetDataError() != AssetData::BundleError::None)
            enterRuntimeFatal();
        else
            renderer.showResourceError("pet state");
        return false;
    }
    collectionSavePending = false;
    return true;
}
#endif


void Game::refreshBaseAnimation(bool preparingStartup)
{
    animations->setBaseAnimation(petBehaviorRuntime->baseAnimation());
    if (petSession.state() != PetSession::State::Ready || flow.is(AppStage::FatalError) || pet.isDead())
        return;
    const uint8_t state = runtime.behavior.stateFor(pet.statSnapshot());
    const uint32_t offset = runtime.idleButtonOffsets[state];
    if (offset == activeIdleButtonsOffset)
        return;
    ButtonBindings idleButtons;
    if (offset && !loadRuntimeIdleButtons(resources.sdCard(), offset, idleButtons))
    {
        resources.recordAssetDataErrorResource("runtime.bin");
        if (preparingStartup) enterFatalState(); // finish_setup_game paints after panel initialization.
        else enterRuntimeFatal();
        return;
    }
    commands->configure(offset ? idleButtons : runtime.buttons, runtime.layout);
    if (!commands->isSlotVisible(commands->selectedSlot()))
        commands->resetSelection();
    activeIdleButtonsOffset = offset;
    requestFullRedraw();
}

bool Game::setStageDaysForCheat(uint32_t value)
{
    if (isRoundComplete()) return false;
    if (pet.isDead()) return false;
    if (!initialized || flow.is(AppStage::FatalError) ||
        evolutionPhase != EvolutionPhase::Idle)
        return false;

#if ENABLE_CAPTURE_GAME
    if (isCaptureActive()) resetMinigames();
#endif
    const uint32_t previous = pet.stageDays();
    pet.setStageDays(value);
    if (petSaves.requestSave() == PetSaveResult::Failed)
    {
        pet.setStageDays(previous);
        return false;
    }
    if (!petSession.refreshUnlockState(false))
        return false;
    // A one-shot may be playing during the hold. Check the new day as soon as
    // normal command playback is idle, before the next daily change.
    cheatEvolutionPending = true;
    return true;
}

PlaybackTickResult Game::tickPlayback(unsigned long now, void (*clearPanel)())
{
    layout->setCommandsVisible(!pet.isDead());
    const bool repaintLayout = animations->takeFullRedrawRequest();
    if (repaintLayout) layout->begin();
    animations->preparePlayback(now);
    if (clearPanel)
    {
        uint8_t layoutId = 0;
        bool fullScreen = false;
        // A newly invalidated layout starts with an opaque 128x160 background.
        if (!repaintLayout || !renderer.currentLayoutId(layoutId, &fullScreen) || fullScreen)
        {
            clearPanel();
            clearPanel = nullptr;
        }
    }
    if (!layout->syncPlayback(pet.statSnapshot()))
    {
        if (clearPanel) clearPanel(); // A partial SD read can leave stale pixels.
        return {PlaybackResult::PlaybackFailed, animations->currentPlaybackRole()};
    }
    return animations->tick(now);
}

bool Game::completePlaybackTick(const PlaybackTickResult &playbackResult)
{
    if (enterDeathIfNeeded()) return !flow.is(AppStage::FatalError);
    // Keep failure handling before completion records and evolution progression.
    handlePlaybackResult(playbackResult.result);
    if (flow.is(AppStage::FatalError))
        return false;
    completeFirstStartIfReady(playbackResult);
    if (flow.is(AppStage::FatalError))
        return false;
#if ENABLE_STAT_EVENTS
    if (playingCommittedEvolution)
    {
        if (!animations->hasFinitePlayback())
        {
            playingCommittedEvolution = false;
            flow.resume(AppOverlay::Evolution);
        }
    }
    else
#endif
    if (playbackResult.result == PlaybackResult::Accepted)
        handleEvolutionResult(updateEvolution(PlaybackResult::Accepted));
    synchronizePlaybackClock();
    return !flow.is(AppStage::FatalError);
}

Game::EvolutionResult Game::settleMutation(Settlement source)
{
    if (enterDeathIfNeeded()) return EvolutionResult::NoChange;
    if (statEventsActive()) return EvolutionResult::NoChange;
    const bool daily = source == Settlement::DailyProgress;
#if !ENABLE_COLLECTION_CATALOG
    if (daily) (void)petSaves.maybeSave();
#endif
    if (!petSession.refreshUnlockState(false, !ENABLE_COLLECTION_CATALOG))
    {
        renderer.showResourceError();
        // Instruction still saves committed arithmetic on unlock failure.
        if (daily || source == Settlement::GuessOutcome) return EvolutionResult::NoChange;
    }
#if ENABLE_COLLECTION_CATALOG
    const auto saved = daily ? petSaves.saveDailyProgress(collectionSavePending) :
                               petSaves.saveCollectionProgress(true, true);
    if (!finishCollectionSave(saved)) return EvolutionResult::NoChange;
#else
    if (!daily &&
        petSaves.saveCollectionProgress(true, true) == PetSaveResult::Failed)
        renderer.showResourceError("pet state");
#endif
    if (daily)
    {
        const EvolutionResult result = handleEvolution();
        if (result != EvolutionResult::NoChange) return result;
    }
    if (daily) refreshBaseAnimation();
    return EvolutionResult::NoChange;
}

void Game::synchronizeTime(uint32_t rtcSeconds)
{
    latestRtcSeconds = rtcSeconds;
    if (!initialized) return;
    if (enterDeathIfNeeded()) return;
    if (pet.pendingActionOutcome() != UINT8_MAX)
    {
        petClock.pause(rtcSeconds);
        return;
    }
    if (isRoundComplete() || hasQueuedStatEvents()) return;
    if (resources.firstAssetDataError() != AssetData::BundleError::None)
    {
        enterRuntimeFatal();
        return;
    }
    if (foregroundHoldsPetClock())
    {
        petClock.pause(rtcSeconds);
        return;
    }
    if (runtime.behavior.manualDays)
    {
        petClock.reset(rtcSeconds);
        catchUpPrimed = false;
        return;
    }
    if (!flow.allowsPetTime()
#if ENABLE_APPEARANCE_SELECTION
        || appearanceSelection->selectingStartupSpecies()
#endif
    )
    {
        clockStarted = false;
        return;
    }
    if (!clockStarted)
    {
        petClock.reset(rtcSeconds);
        clockStarted = true;
        catchUpPrimed = false;
    }
    synchronizePlaybackClock();
    petClock.observe(rtcSeconds);
    if (petClock.due() > 1) petSaves.beginBatch();
    if (petClock.pending())
    {
        // One event boundary per loop keeps playback and voltage sampling live.
        const uint32_t consumedDays = settlePetDays(petClock.due());
        if (pet.isDead()) return;
        if (consumedDays != 0) petClock.consume(consumedDays);
        catchUpPrimed = consumedDays != 0;
        if (hasQueuedStatEvents() || isRoundComplete())
            petClock.pause(rtcSeconds);
    }
    // Time spent draining the snapshot must precede new input too.
    if (initialized && !petClock.pending()) petClock.observe(rtcSeconds);
    if (initialized && !petClock.pending())
    {
        catchUpPrimed = false;
        // Periodic write failures retain their existing retry cadence.
        (void)petSaves.endBatch();
    }
}

uint32_t Game::settlePetDays(uint32_t dueDays)
{
    if (enterDeathIfNeeded()) return 0;
    const EvolutionResult progress = updateEvolution(PlaybackResult::Accepted);
    handleEvolutionResult(progress);
    if (progress != EvolutionResult::NoChange || animations->isBusy()) return 0;

    uint32_t days = 1;
    // Settle already-matching unlock/acquisition predicates on the first
    // day before skipping a stable interval (which may end in death).
    if (!runtime.behavior.manualDays && runtime.behavior.dayResetCount == 0 && catchUpPrimed && dueDays > 1 &&
#if ENABLE_STAT_EVENTS
        !statEventsActive() &&
#endif
        !petBehaviorRuntime->catchUpDays(appearanceLoader, dueDays, days))
    {
        enterRuntimeFatal();
        return 0;
    }
    if (!petBehaviorRuntime->advancePetDay(days))
    {
        renderer.showResourceError("pet state");
        if (statEventsActive()) return 0;
        return days;
    }
    if (enterDeathIfNeeded()) return days;
    if (statEventsActive()) return days;
#if ENABLE_DAILY_POST_PROCESSING
    if (settleMutation(Settlement::DailyProgress) != EvolutionResult::NoChange)
        return flow.is(AppStage::FatalError) ? 0 : days;
#else
    refreshBaseAnimation();
#endif
    return days;
}

Game::EvolutionResult Game::handleEvolution(bool fromPendingAction)
{
    if (enterDeathIfNeeded()) return EvolutionResult::NoChange;
    if (fromPendingAction && isRoundComplete()) return EvolutionResult::NoChange;
    const EvolutionResult result = beginEvolution(fromPendingAction);
    handleEvolutionResult(result);
    return result;
}

void Game::handleEvolutionResult(EvolutionResult result)
{
#if ENABLE_APPEARANCE_SELECTION
    if (result != EvolutionResult::NoChange && flow.is(AppStage::Appearance))
    {
        // Both animated and immediate Evolution invalidate the old-species options.
        appearanceSelection->exit();
        enterCommand();
    }
#endif
    if (result == EvolutionResult::InProgress) flow.suspend(AppOverlay::Evolution);
    else flow.resume(AppOverlay::Evolution);
    if (result == EvolutionResult::FatalFailure ||
        (result == EvolutionResult::Failed && pet.pendingActionOutcome() != UINT8_MAX))
        enterRuntimeFatal();
    else if (result == EvolutionResult::Failed)
        renderer.showResourceError();
}

void Game::enterFatalState()
{
#if PLAY_BACKGROUND_MUSIC
    animations->pauseBackground();
#endif
    initialized = false;
    pendingFirstStartCompletion = false;
    cheatEvolutionPending = false;
    cancelForeground();
    flow.enter(AppStage::FatalError);
}

void Game::enterRuntimeFatal()
{
    enterFatalState();
    renderer.showResourceError();
}

bool Game::beginStartupAnimation()
{
#if PLAY_BACKGROUND_MUSIC
    animations->pauseBackground();
#endif
#if ENABLE_STARTUP_ANIMATION
    const bool hasIntro = animations->hasAnimation(FirmwarePlaybackRole::StartIntro);
    const bool hasSpeciesStart = animations->hasAnimation(FirmwarePlaybackRole::Start)
#if ENABLE_APPEARANCE_SELECTION
        && (!runtime.startupSpeciesCount || pet.isFirstLaunchComplete())
#endif
        ;
    const bool needsFirstStart = ENABLE_FIRST_START_ANIMATION && !pet.isFirstStartCompleted();
    const bool hasFirstStart = animations->hasAnimation(FirmwarePlaybackRole::FirstStart);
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
        const unsigned long duration = animations->playbackDuration(role);
        sequence[sequenceCount++] = Animation(role, max(startupSegmentMs, duration), true);
    }

    if (animations->replace(AnimationSequence(sequence, sequenceCount)) !=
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
        if (!appearanceSelection->startSpecies(runtime.startupSpecies, runtime.startupSpeciesCount))
        {
            enterRuntimeFatal();
            return false;
        }
        layout->setCommandsVisible(false);
        petClock.reset(latestRtcSeconds);
        clockStarted = false;
        flow.enter(AppStage::Appearance);
        dirtySelect = false;
        return true;
    }
#endif
    enterCommand();
#if ENABLE_EVENT_LINKS
    const uint16_t startup = runtime.statEvents.startupActionPlusOne;
    if (startup && pet.consumeStartupAction())
    {
        runStartupStep(static_cast<uint8_t>(startup - 1));
        return true;
    }
    startupSequenceActive = startup && pet.startupCursor() < runtime.statEvents.startupFollowing;
#endif
    return false;
}

#if ENABLE_EVENT_LINKS
void Game::runStartupStep(uint8_t action)
{
    startupSequenceActive = pet.startupCursor() < runtime.statEvents.startupFollowing;
    executeCommand({CommandResultKind::UserAction, action});
    if (initialized && !saveNow()) renderer.showResourceError("pet state");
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

    if (animations->hasAnimationPending(FirmwarePlaybackRole::FirstStart))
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

void Game::handlePlaybackResult(PlaybackResult playbackResult)
{
    if (playbackResult != PlaybackResult::PlaybackFailed)
        return;

    if (resources.firstAssetDataError() != AssetData::BundleError::None)
    {
        enterRuntimeFatal();
        return;
    }
    if (pet.isDead()) { renderer.showResourceError(); return; }

    const EvolutionResult evolutionResult = updateEvolution(playbackResult);
    handleEvolutionResult(evolutionResult);
    if (evolutionResult != EvolutionResult::NoChange)
        return;

#if ENABLE_GUESS_GAME || ENABLE_COMMAND_PREDICT || ENABLE_INSTRUCTION_RESPONSE || ENABLE_CAPTURE_GAME
    if (flow.isMinigame())
    {
        if (flow.is(AppStage::Predict) || flow.is(AppStage::Instruction)) renderer.showResourceError();
#if ENABLE_GUESS_GAME
        if (flow.is(AppStage::Guess)) recoverGuessPlayback();
#endif
#if ENABLE_COMMAND_PREDICT
        if (flow.is(AppStage::Predict)) animations->cancelAll();
#endif
        return;
    }
#endif

    if (flow.is(AppStage::Command))
    {
        animations->cancelAll();
        renderer.showResourceError();
    }
}

bool Game::isDead() const { return pet.isDead(); }

void Game::OnDeathKey()
{
    if (initialized && pet.isDead()) resetPet();
}

#if ENABLE_DEATH
bool Game::enterDeathIfNeeded(bool persisted)
{
    if (!pet.evaluateDeath()) return false;
    if (deathPresented) return true;
    deathPresented = true;
    pendingFirstStartCompletion = cheatEvolutionPending = false;
    cancelForeground();
#if ENABLE_COLLECTION_CATALOG
    collectionSavePending = false;
#endif
    commands->resetSelection();
    petClock.reset(latestRtcSeconds);
    clockStarted = false;
    petSaves.resetTransientState();
    deathSavePending = !persisted && petSaves.saveLifeState() != PetSaveResult::Persisted;
    deathSaveRetryAt = millis();
#if ENABLE_EVENT_LINKS
    if (runtime.statEvents.linkCount &&
        !deathEventPages(resources.sdCard(), runtime.statEvents, statEventPages, statEventPageCount))
        enterRuntimeFatal();
#endif
    refreshBaseAnimation();
    animations->requestFullRedraw();
    dirtySelect = false;
    if (deathSavePending) renderer.showResourceError("pet state");
    return true;
}

void Game::retryDeathSave()
{
    if (!deathSavePending || millis() - deathSaveRetryAt < 1000UL) return;
    deathSaveRetryAt = millis();
    deathSavePending = petSaves.saveLifeState() != PetSaveResult::Persisted;
    if (deathSavePending) renderer.showResourceError("pet state");
    else animations->requestFullRedraw();
}
#endif
