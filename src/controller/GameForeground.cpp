#include "resources/AssetResources.h"
#include "controller/Game.h"
#include "pet/Pet.h"
#include "display/Renderer.h"
#if defined(STM32F103xB)
#include "platform/ButtonInput.h"
extern ButtonInput buttons;
#endif

#if ENABLE_SHOP
void Game::finishShopPlayback(bool restoreDisplay) {
    if (shopEvolutionPending) {
        shopEvolutionPending = false;
        enterCommand();
        const EvolutionResult result = handleEvolution();
        if (result != EvolutionResult::NoChange && result != EvolutionResult::Failed) {
            shop.close();
            if (result == EvolutionResult::Completed) requestFullRedraw();
            return;
        }
        flow.enter(AppStage::Shop);
        restoreDisplay |= result == EvolutionResult::Failed;
    }
    if (restoreDisplay && !shop.redraw()) enterRuntimeFatal();
}
#endif

#if ENABLE_SHOP || ENABLE_COLLECTION_CATALOG
bool Game::startForegroundPlayback(AssetData::AnimationRef reference, uint8_t version) {
    Animation animation = Animation::complete(reference);
    animation.versionIndex = version;
    if (animations.replace(AnimationSequence(&animation, 1)) == PlaybackResult::Accepted) return true;
    enterRuntimeFatal();
    return false;
}

bool Game::tickForegroundPlayback() {
    if (tickPlayback(millis()).result == PlaybackResult::PlaybackFailed) {
        enterRuntimeFatal();
        return false;
    }
    if (animations.hasFinitePlayback()) return false;
    foregroundPlayback = false;
    animations.cancelAll();
    return true;
}
#endif

bool Game::updateExclusiveForeground() {
#if ENABLE_STAT_EVENTS
    if (presentStatEvents(millis())) return true;
#endif
    if (!flow.holdsPetClock()) return false;
#if ENABLE_SHOP || ENABLE_COLLECTION_CATALOG
    if (foregroundPlayback) {
        if (!tickForegroundPlayback()) return true;
#if ENABLE_SHOP
        if (flow.is(AppStage::Shop)) { finishShopPlayback(true); return true; }
#endif
#if ENABLE_COLLECTION_CATALOG
        if (!collectionCatalog.redraw()) enterRuntimeFatal();
#endif
    }
#if ENABLE_SHOP
    else if (flow.is(AppStage::Shop) && shopEvolutionPending) finishShopPlayback();
#endif
#endif
    return true;
}

void Game::requestFullRedraw() { redrawForeground(RedrawMode::Deferred); }

void Game::redrawAllNow(void (*clearPanel)()) {
    if (clearPanel && initialized && flow.is(AppStage::Command)
#if ENABLE_STAT_EVENTS
        && !statEventPresentation.address && !isRoundComplete()
#endif
    ) {
        renderActiveFrame(millis(), true, clearPanel);
        return;
    }
    if (clearPanel) clearPanel();
    redrawForeground(RedrawMode::Wake);
}

void Game::redrawForeground(RedrawMode mode) {
    if (!initialized) return;
#if ENABLE_CAPTURE_GAME
    if (isCaptureActive()) return games.capture.redraw();
#endif
#if ENABLE_STAT_EVENTS
    if (redrawStatEvents()) return;
#endif
    if (mode == RedrawMode::Deferred) dirtySelect = true;
#if ENABLE_PROJECT_MENUS
    if (flow.is(AppStage::Menu)) {
        if (!projectMenu.redraw()) enterRuntimeFatal();
        return;
    }
#endif
#if ENABLE_SHOP
    if (flow.is(AppStage::Shop) && !foregroundPlayback) {
        if (!shop.redraw()) enterRuntimeFatal();
        return;
    }
#endif
#if ENABLE_COLLECTION_CATALOG
    if (flow.is(AppStage::Collection)) {
        if (foregroundPlayback) animations.requestFullRedraw(mode == RedrawMode::Recovery);
        else if (!collectionCatalog.redraw()) enterRuntimeFatal();
        return;
    }
#endif
    if (mode != RedrawMode::Wake) {
        animations.requestFullRedraw(mode == RedrawMode::Recovery);
#if ENABLE_APPEARANCE_SELECTION
        if (flow.is(AppStage::Appearance)) appearanceSelection.requestFullRedraw();
#endif
        return;
    }

    renderActiveFrame(millis(), true);
}

void Game::renderActiveFrame(unsigned long now, bool wake, void (*clearPanel)()) {
    // Keep the idle frame from immediately painting over a save warning.
    // Never defer wake, foreground transitions or finite playback.
    if (showingSaveWarning) {
        if (!wake && flow.is(AppStage::Command) && !animations.hasFinitePlayback() &&
            static_cast<uint16_t>(now - saveWarningAt) < 1200) return;
        showingSaveWarning = false;
        animations.requestFullRedraw();
    }
#if ENABLE_APPEARANCE_SELECTION
    if (flow.is(AppStage::Appearance)) {
        // A STOP wake must not resume base music behind the appearance chooser.
        layout.updateValues(pet.persistentState());
        if (wake) appearanceSelection.requestFullRedraw();
        appearanceSelection.render(now);
        if (wake) { dirtySelect = false; return; }
    } else
#endif
    {
        if (wake) animations.requestFullRedraw();
        const auto playback = tickPlayback(now, clearPanel);
#if PLAY_BACKGROUND_MUSIC
        const bool home = flow.is(AppStage::Command) && playback.result == PlaybackResult::Accepted;
#endif
        if (!completePlaybackTick(playback)) return;
#if ENABLE_APPEARANCE_SELECTION
        if (wake && flow.is(AppStage::Appearance)) {
            appearanceSelection.requestFullRedraw();
            appearanceSelection.render(now);
        }
#endif
        layout.updateValues(pet.persistentState());
#if PLAY_BACKGROUND_MUSIC
        if (home && flow.is(AppStage::Command) && !animations.isBusy())
            animations.resumeBackground();
#endif
    }
#if defined(STM32F103xB)
    // Finish the current DMA window, but service newly sampled navigation
    // before fetching both icons for an already stale selection.
    if (!wake && dirtySelect && buttons.pendingPress() && !buttons.isDebouncedHeld()) return;
#endif
    if (!wake && dirtySelect && !layout.drawSelection())
        animations.requestFullRedraw();
    dirtySelect = false;
#if HAS_DEBUG_DISPLAY
    renderer.renderDebugOverlay();
#endif
}

bool Game::hasTransientAnimation() const { return hasQueuedStatEvents() || animations.isBusy(); }

bool Game::blocksShortButtonInput() const {
#if ENABLE_STAT_EVENTS
#if ENABLE_EVENT_LINKS
    if (showingOptions) return false;
#endif
    if (statEventPresentation.address) return true;
#endif
    // Looping home and death screens must remain operable.
    if (!animations.hasFinitePlayback()) return false;
#if ENABLE_GUESS_GAME
    if (flow.is(AppStage::Guess) &&
        (games.guess.phase == GuessPhase::Reveal || games.guess.phase == GuessPhase::Choose))
        return false;
#endif
    uint8_t layoutId;
    bool fullScreen;
    return renderer.currentLayoutId(layoutId, &fullScreen) && fullScreen;
}

bool Game::preventsIdleSleep() const {
#if ENABLE_CAPTURE_GAME
    if (isCaptureActive() && games.capture.clockRunning()) return true;
#endif
    return hasQueuedStatEvents() || capturesInstructionInput() || animations.hasFinitePlayback();
}

#if ENABLE_CAPTURE_GAME
bool Game::isCaptureActive() const { return flow.is(AppStage::Capture) && games.capture.active(); }
#endif

bool Game::canReturnHome() const {
#if ENABLE_APPEARANCE_SELECTION
    if (appearanceSelection.selectingStartupSpecies()) return false;
#endif
    if (!initialized || pet.isDead() || isRoundComplete() ||
        flow.is(AppStage::Battery) || flow.is(AppStage::FatalError)) return false;
    return !flow.is(AppStage::Command) || animations.hasFinitePlayback() || hasQueuedStatEvents();
}

void Game::OnReturnHome() {
    if (!canReturnHome()) return;
    const bool wasStartup = flow.is(AppStage::Startup);
    const bool wasMinigame = flow.isMinigame();
    if (evolutionPhase == EvolutionPhase::Source) {
        // Skip the remaining visuals after saving the pending species change.
        handleEvolutionResult(commitEvolution(false));
        if (!initialized || pet.isDead()) return;
    }
#if ENABLE_SHOP
    cheatEvolutionPending |= shopEvolutionPending;
#endif
    cancelForeground();
    if (wasStartup) {
        completeFirstStartIfReady({PlaybackResult::Accepted, FirmwarePlaybackRole::FirstStart});
        if (initialized && finishStartup()) return;
        if (!initialized) return;
    }
    if (wasMinigame && !petSession.refreshUnlockState(false))
        renderer.showResourceError();
    refreshBaseAnimation();
    requestFullRedraw();
    synchronizePlaybackClock();
}

void Game::stopPlaybackForSleep() {
#if PLAY_BACKGROUND_MUSIC
    animations.pauseBackground();
#endif
    animations.cancelAll();
    petBehaviorRuntime.interruptPendingActionPlayback();
    synchronizePlaybackClock();
}
void Game::enterLowBattery() {
    // One synchronous attempt now, at most one retry after power returns.
    if (!initialized) return;
    petSaves.saveForLowBattery();
    startBatteryAnimation();
}

void Game::startBatteryAnimation() {
#if PLAY_BACKGROUND_MUSIC
    animations.pauseBackground();
#endif
    if (!initialized) return;
#if ENABLE_INSTRUCTION_RESPONSE
    if (capturesInstructionInput()) {
        resetMinigames();
        enterCommand();
        layout.begin();
        synchronizePlaybackClock();
    }
#endif
#if ENABLE_SHOP
    if (flow.is(AppStage::Shop)) foregroundPlayback = false;
#endif
    evolutionPhase = EvolutionPhase::Idle;
    flow.resume(AppOverlay::Evolution);
    flow.suspend(AppOverlay::Battery);
    animations.startBatteryAnimation();
    handlePlaybackResult(tickPlayback(millis()).result);
}

void Game::endBatteryAnimation() {
    if (!initialized) return;
    flow.resume(AppOverlay::Battery);
    if (!petSaves.recoverBatterySave()) renderer.showResourceError("pet state");
    if (flow.is(AppStage::StartupPending)) startStartupAnimation();
    requestFullRedraw();
}

void Game::updateBatteryAnimation(unsigned long now) {
    if (!initialized) return;
    animations.updateBatteryAnimation(now);
#if HAS_DEBUG_DISPLAY
    renderer.renderDebugOverlay();
#endif
}

void Game::handleKey(ForegroundKey key) {
    if (!initialized || blocksShortButtonInput()) return;
    const bool confirm = key == ForegroundKey::Confirm;
    const bool forward = key == ForegroundKey::Next;
#if ENABLE_STAT_EVENTS
#if ENABLE_EVENT_LINKS
    if (showingOptions) {
        optionFrame = 0;
        if (confirm) {
            showingOptions = false;
            statEventPresentation = {};
            if (!settleStatMutation({pet.statSnapshot(), kChooseOption, false})) enterRuntimeFatal();
            optionIndex = 0;
            requestFullRedraw();
        } else {
            const uint8_t count = pet.progress().options;
            optionIndex = (optionIndex + (forward ? 1 : count - 1)) % count;
            if (!showOption()) enterRuntimeFatal();
        }
        return;
    }
#endif
    if (hasQueuedStatEvents()) return;
    if (isRoundComplete()) {
        if (confirm) resetPet();
        return;
    }
#endif
    if (pet.isDead()) { OnDeathKey(); return; }
    if (pet.pendingActionOutcome() != UINT8_MAX) return;
    if (hasPendingTime()) {
        // Navigation stays responsive during catch-up. Confirm may only replace command playback.
        if (confirm && !(flow.is(AppStage::Command) && animations.isBusy())) return;
        if (!confirm && !flow.allowsMenuNavigation()) return;
    }
    switch (flow.stage()) {
#if ENABLE_PROJECT_MENUS
    case AppStage::Menu:
        if (confirm) confirmProjectMenu();
        else if (!projectMenu.move(forward)) enterRuntimeFatal();
        return;
#endif
#if ENABLE_SHOP
    case AppStage::Shop:
    {
        if (foregroundPlayback || shopEvolutionPending) return;
        if (!confirm) {
            if (!shop.move(forward)) enterRuntimeFatal();
            return;
        }
        const uint32_t previousDays = pet.stageDays();
        AssetData::AnimationRef animation = {};
        if (!shop.confirm(animation)) return enterRuntimeFatal();
        if (enterDeathIfNeeded()) return;
        shopEvolutionPending = pet.stageDays() != previousDays;
        if (!shop.active()) {
            leaveStaticForeground(true);
        } else if (animation.valid()) {
            foregroundPlayback = startForegroundPlayback(animation);
            if (foregroundPlayback) animations.requestFullRedraw();
        } else if (shopEvolutionPending)
            finishShopPlayback();
        return;
    }
#endif
#if ENABLE_COLLECTION_CATALOG
    case AppStage::Collection:
    {
        if (!confirm) {
            if (!foregroundPlayback && !collectionCatalog.move(forward)) enterRuntimeFatal();
            return;
        }
        if (foregroundPlayback) {
            foregroundPlayback = false;
            animations.cancelAll();
            if (!collectionCatalog.redraw()) enterRuntimeFatal();
            return;
        }
        if (!collectionCatalog.confirm()) return enterRuntimeFatal();
        AssetData::AnimationRef replay = {};
        uint8_t version = 0;
        if (collectionCatalog.takeReplay(replay, version)) {
            foregroundPlayback = startForegroundPlayback(replay, version);
            return;
        }
        if (!collectionCatalog.active()) {
            uint8_t species = 0, outfit = 0;
            if (collectionCatalog.takeActivation(species, outfit)) {
                const AppearanceChangeResult result = petSession.changeSpecies(species, outfit, PetSession::SpeciesChange::Collection);
                if (enterDeathIfNeeded()) return;
                if (result == AppearanceChangeResult::ConfigurationFailed ||
                    result == AppearanceChangeResult::UnlockFailed ||
                    result == AppearanceChangeResult::PetStateRejected)
                    return enterRuntimeFatal();
                if (result == AppearanceChangeResult::SaveFailed) renderer.showResourceError("pet state");
                cheatEvolutionPending = false;
                refreshBaseAnimation();
            }
#if ENABLE_PROJECT_MENUS
            if (projectMenu.active()) {
                flow.enter(AppStage::Menu);
                if (!projectMenu.redraw()) enterRuntimeFatal();
                return;
            }
#endif
            leaveStaticForeground(false);
        }
        return;
    }
#endif
#if ENABLE_APPEARANCE_SELECTION
    case AppStage::Appearance:
    {
        if (!confirm) {
            appearanceSelection.move(forward);
            if (appearanceSelection.selectingStartupSpecies() &&
                !appearanceSelection.startupChoice().animation.valid()) enterRuntimeFatal();
            return;
        }
        if (appearanceSelection.selectingStartupSpecies()) return confirmStartupSpecies();
        uint8_t selectedOutfit = 0;
        bool requiresUnlock = false;
        const bool confirmed = appearanceSelection.onConfirm(selectedOutfit, requiresUnlock);
        if (!appearanceSelection.isActive()) enterCommand();
        if (confirmed) {
            const AppearanceChangeResult result =
                petSession.applyOutfit(selectedOutfit, requiresUnlock);
            if (enterDeathIfNeeded()) return;
            if (result == AppearanceChangeResult::Applied) {
                appearanceSelection.exit();
                enterCommand();
                refreshBaseAnimation();
            } else if (result == AppearanceChangeResult::ConfigurationFailed) {
                enterRuntimeFatal();
                return;
            }
        }
        animations.requestFullRedraw();
        return;
    }
#endif

#if ENABLE_GUESS_GAME
    case AppStage::Guess:
    {
        if (!confirm) chooseGuess(forward);
        else if (games.guess.phase != GuessPhase::Finished) {
            animations.cancelAll();
            games.guess.phase = GuessPhase::Cancel;
            games.guess.began = millis();
        }
        return;
    }
#endif
#if ENABLE_CAPTURE_GAME
    case AppStage::Capture:
    {
        if (!confirm) { games.capture.move(forward ? 1 : -1); return; }
        const uint32_t previousDays = pet.stageDays();
        games.capture.confirm();
        cheatEvolutionPending |= pet.stageDays() != previousDays;
        return;
    }
#endif

    case AppStage::Command:
    {
        if (!confirm) {
            commands.move(forward);
            dirtySelect = true;
            return;
        }
        executeCommand(commands.selectedCommand());
        return;
    }
    default:
        return;
    }
}

#if ENABLE_PROJECT_MENUS
void Game::confirmProjectMenu() {
    ProjectMenuSession::Entry entry;
    if (!projectMenu.confirm(entry)) return enterRuntimeFatal();
    if (!projectMenu.active()) return leaveStaticForeground(true);
    if (entry.kind == ProjectMenuSession::Kind::UserAction)
        executeCommand({CommandResultKind::UserAction, static_cast<uint8_t>(entry.target)});
    else if (entry.kind == ProjectMenuSession::Kind::SystemCommand) {
        const auto *command = findCompiledSystemCommand(static_cast<RuntimeSystemCommandId>(entry.target));
        executeCommand(command ? *command : CommandBinding{});
    }
}

#endif

bool Game::foregroundHoldsPetClock() const { return isCaptureActive() || flow.holdsPetClock(); }

void Game::synchronizePlaybackClock() {
    if (pet.pendingActionOutcome() != UINT8_MAX || isCaptureActive() || isRoundComplete() || hasQueuedStatEvents()) {
        petClock.pause(latestRtcSeconds);
        return;
    }
    const bool interactiveGame = HAS_MINIGAMES && (flow.is(AppStage::Predict) || flow.is(AppStage::Instruction));
    if (!interactiveGame && !flow.is(AppStage::Command) && !flow.is(AppStage::Appearance) &&
        !flow.is(AppStage::Evolution)) return;
    if (capturesInstructionInput() || animations.hasFinitePlayback()) petClock.pause(latestRtcSeconds);
    else petClock.resume(latestRtcSeconds);
}

#if ENABLE_PROJECT_MENUS || ENABLE_SHOP || ENABLE_COLLECTION_CATALOG
void Game::prepareStaticForeground() {
    petClock.pause(latestRtcSeconds);
    animations.cancelAll();
}

void Game::leaveStaticForeground(bool restoreBase) {
    enterCommand();
    petClock.resume(latestRtcSeconds);
    if (restoreBase) refreshBaseAnimation();
    requestFullRedraw();
}
#endif

void Game::enterCommandForeground(CommandBinding command) {
#if ENABLE_PROJECT_MENUS
    if (command.kind == CommandResultKind::Menu) {
        prepareStaticForeground();
        flow.enter(AppStage::Menu);
        if (!projectMenu.open(command.parameter)) enterRuntimeFatal();
        return;
    }
#endif
    if (command.kind == CommandResultKind::AdvanceDay) {
        settlePetDays(1);
        return;
    }
#if ENABLE_SHOP
    if (command.kind == CommandResultKind::Shop || command.kind == CommandResultKind::Inventory) {
        prepareStaticForeground();
        if (!shop.start(command.kind == CommandResultKind::Inventory)) enterRuntimeFatal();
        else flow.enter(AppStage::Shop);
        return;
    }
#endif
#if ENABLE_COLLECTION_CATALOG
    if (command.kind == CommandResultKind::Collection) {
        prepareStaticForeground();
        if (!collectionCatalog.start()) enterRuntimeFatal();
        else flow.enter(AppStage::Collection);
        return;
    }
#endif

#if ENABLE_COMMAND_OUTFIT
    if (command.kind == CommandResultKind::Outfit) {
        if (appearanceSelection.start(pet.speciesSlot(), pet.outfitSlot(),
                                       pet.outfitUnlockMask())) {
            flow.enter(AppStage::Appearance);
            animations.cancelAll();
            animations.requestFullRedraw();
        }
        return;
    }
#endif

#if ENABLE_CAPTURE_GAME
    if (command.kind == CommandResultKind::CaptureGame) {
        resetMinigames();
        animations.cancelAll();
        if (games.capture.start(renderer, resources, *this, runtime.captureArtworkSpeciesSlot)) {
            capturePet.restoreState(pet.persistentState());
            captureChanged = false;
            petClock.pause(latestRtcSeconds);
            flow.enter(AppStage::Capture);
        } else {
            resources.recordAssetDataErrorResource("/capture.data");
            enterRuntimeFatal();
        }
        return;
    }
#endif
#if ENABLE_INSTRUCTION_RESPONSE
    if (command.kind == CommandResultKind::Instruction || command.kind == CommandResultKind::InstructionGame) {
        const TrainingRuntimeCourse *training = nullptr;
#if ENABLE_TRAINING_COURSES
        if (command.kind == CommandResultKind::Instruction) {
            training = runtime.instruction.trainingCourse(static_cast<TrainingMode>(command.parameter));
            if (training != nullptr) {
                const auto &settings = training->settings;
                if (settings.gateSlot != UINT8_MAX && pet.customStat(settings.gateSlot) != settings.gateValue)
                    return;
            } else if (static_cast<TrainingMode>(command.parameter) != TrainingMode::None)
                return;
        }
#endif
#if !ENABLE_LEGACY_INSTRUCTION_RESPONSE
        if (training == nullptr) return;
#endif
        petClock.pause(latestRtcSeconds);
        resetMinigames();
        animations.cancelAll();
        games.instruction.startScreen(runtime.instruction, training);
        flow.enter(AppStage::Instruction);
        return;
    }
#endif
#if ENABLE_COMMAND_PREDICT
    if (command.kind == CommandResultKind::Predict) {
        resetMinigames();
        if (startPrediction()) flow.enter(AppStage::Predict);
        return;
    }
#endif
#if ENABLE_GUESS_GAME
    if (command.kind == CommandResultKind::Guess) {
        resetMinigames();
        startGuess();
        flow.enter(AppStage::Guess);
    }
#endif
}

#if HAS_MINIGAMES
void Game::resetMinigames() {
#if ENABLE_CAPTURE_GAME
    games.capture.cancel();
#endif
#if ENABLE_INSTRUCTION_RESPONSE
    games.instruction.cancel();
#endif
#if ENABLE_GUESS_GAME
    games.guess = {};
#endif
    // The next game tick restores the command layout after a cancel or terminal event.
    if (flow.isMinigame()) flow.enter(AppStage::MinigameExit);
}
#endif

void Game::cancelForeground() {
#if ENABLE_STAT_EVENTS
    clearStatEventPresentation();
#endif
#if ENABLE_PROJECT_MENUS
    projectMenu.close();
#endif
#if ENABLE_SHOP
    shop.close();
    shopEvolutionPending = false;
#endif
#if ENABLE_SHOP || ENABLE_COLLECTION_CATALOG
    foregroundPlayback = false;
#endif
    animations.cancelAll();
    evolutionPhase = EvolutionPhase::Idle;
#if ENABLE_COLLECTION_CATALOG
    collectionCatalog.exit();
#endif
#if ENABLE_APPEARANCE_SELECTION
    appearanceSelection.exit();
#endif
#if HAS_MINIGAMES
    resetMinigames();
#endif
    enterCommand();
}

void Game::enterCommand() {
    flow.enter(AppStage::Command);
    dirtySelect = true;
}

#if ENABLE_INSTRUCTION_RESPONSE
bool Game::capturesInstructionInput() const { return flow.is(AppStage::Instruction) && games.instruction.active(); }
void Game::instructionInput(uint8_t held, uint8_t pressed, uint32_t timestamp) {
    if (capturesInstructionInput()) games.instruction.input(held, pressed, timestamp);
}
void Game::instructionPending(bool pending, uint32_t at, uint8_t raw) {
    if (capturesInstructionInput()) games.instruction.pendingInput(pending, at, raw);
}
#endif

#if HAS_MINIGAMES
bool Game::updateMinigame(bool confirmPending) {
    if (flow.isMinigame()) {
        const uint32_t previousDays = pet.stageDays();
        bool active = false;
#if ENABLE_GUESS_GAME
        if (flow.is(AppStage::Guess)) {
            updateGuess();
            active = games.guess.phase != GuessPhase::Finished;
        }
#endif
#if ENABLE_COMMAND_PREDICT
        if (flow.is(AppStage::Predict)) active = animations.isBusy();
#endif
#if ENABLE_CAPTURE_GAME
        if (flow.is(AppStage::Capture)) games.capture.update(confirmPending);
#endif
#if ENABLE_INSTRUCTION_RESPONSE
        if (flow.is(AppStage::Instruction)) games.instruction.updateScreen(renderer, resources, runtime);
#endif
        cheatEvolutionPending |= pet.stageDays() != previousDays;
        if (isCaptureActive()) return true;
#if ENABLE_INSTRUCTION_RESPONSE
        uint32_t instructionMask = 0;
        uint8_t instructionCount = 0;
        if (flow.is(AppStage::Instruction) && games.instruction.consumeCompletion(instructionMask, instructionCount)) {
            const uint32_t previousDays = pet.stageDays();
            // Consume before commit/save: a failed disk write must never replay arithmetic.
            if (!petBehaviorRuntime.applyInstructionResults(runtime.instruction, instructionMask, instructionCount, games.instruction.trainingMode()))
                renderer.showResourceError("pet state");
            else {
                cheatEvolutionPending |= pet.stageDays() != previousDays;
                settleMutation(Settlement::InstructionCompletion);
                if (pet.isDead()) return true;
#if ENABLE_STAT_EVENTS
                if (presentStatEvents(millis())) return true;
#endif
            }
        }
        if (capturesInstructionInput()) return true;
#endif
        if (enterDeathIfNeeded()) return true;
        if (!active) {
            if (!petSession.refreshUnlockState(false))
                renderer.showResourceError();
            enterCommand();
            layout.begin();
            animations.requestFullRedraw();
            dirtySelect = true;
            synchronizePlaybackClock();
        }
    }
    return false;
}
#endif
