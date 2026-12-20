#pragma once

#include <Arduino.h>
#include "controller/AppFlowController.h"
#include "animation/AnimationController.h"
#include "controller/CommandController.h"
#include "display/LayoutRenderer.h"
#include "pet/PetBehaviorRuntime.h"
#if ENABLE_COLLECTION_CATALOG
#include "collection/CollectionCatalog.h"
#endif
#if ENABLE_APPEARANCE_SELECTION
#include "appearance/AppearanceSelectionController.h"
#endif
#include "appearance/AppearanceLoader.h"
#include "pet/PetSaveController.h"
#include "resources/RuntimeContractLoader.h"
#include "pet/PetSession.h"
#if HAS_MINIGAMES
#include "game/Minigames.h"
#endif
#include "pet/PetClock.h"
#if ENABLE_STAT_EVENTS
#include "pet/PetStatEvents.h"
#endif
#if ENABLE_PROJECT_MENUS
#include "controller/ProjectMenuSession.h"
#endif
#if ENABLE_SHOP
#include "shop/ShopSession.h"
#endif

class Pet;
enum class PetBehaviorGuessOutcome : uint8_t;
class PetStorage;
class Renderer;
class AssetResources;

class Game : private PetSessionHost
#if ENABLE_CAPTURE_GAME
           , private CaptureOutcomeHost
#endif
{
public:
    Game(Pet &pet, PetStorage &petStorage, Renderer &renderer, AssetResources &resources, AppearanceLoader &appearanceLoader);

    Game(const Game &) = delete;
    Game &operator=(const Game &) = delete;

    bool setup_game();
    bool prepare_game();
    bool finish_setup_game(void (*backgroundReady)() = nullptr);
    void loop_game(bool confirmPending = false);
    void synchronizeTime(uint32_t rtcSeconds);
    bool hasPendingTime() const { return petClock.pending() && initialized; }
    bool isReady() const { return initialized; }
    bool isDead() const;
#if ENABLE_STAT_EVENTS
    bool isRoundComplete() const;
#else
    static constexpr bool isRoundComplete() { return false; }
#endif
    void OnDeathKey();
    void requestFullRedraw();
    void redrawAllNow(void (*clearPanel)() = nullptr);
    bool saveNow();
    bool startStartupAnimation();
    bool hasTransientAnimation() const;
    bool blocksShortButtonInput() const;
    bool preventsIdleSleep() const;
    void stopPlaybackForSleep();
    bool audioActive() const;
    bool isCollectionCatalogActive() const;
    void enterLowBattery();
    void startBatteryAnimation();
    void endBatteryAnimation();
    void updateBatteryAnimation(unsigned long now);

#if ENABLE_INSTRUCTION_RESPONSE
    bool capturesInstructionInput() const;
    void instructionInput(uint8_t held, uint8_t pressed, uint32_t timestamp);
    void instructionPending(bool pending, uint32_t at, uint8_t raw);
#else
    static constexpr bool capturesInstructionInput() { return false; }
#endif
    void OnLeftKey() { handleKey(ForegroundKey::Previous); }
    void OnRightKey() { handleKey(ForegroundKey::Next); }
    void OnConfirmKey() { handleKey(ForegroundKey::Confirm); }
    bool canReturnHome() const;
    void OnReturnHome();
#if ENABLE_CAPTURE_GAME
    bool isCaptureActive() const;
#else
    static constexpr bool isCaptureActive() { return false; }
#endif
#if ENABLE_PROJECT_MENUS
    bool isProjectMenuActive() const { return flow.is(AppStage::Menu); }
#endif
    bool resetPet();
    bool setStageDaysForCheat(uint32_t value);

private:
#if ENABLE_CAPTURE_GAME
    bool onCaptureOutcome(CaptureAssets &assets, const CaptureAssets::Target *target,
                          const CollectionRoundStats &round, int32_t score,
                          CatchResult &result) override;
    Pet capturePet;
    bool captureChanged = false;
#endif

    enum class ForegroundKey : uint8_t { Previous, Next, Confirm };
    enum class RedrawMode : uint8_t { Deferred, Wake, Recovery };

#if ENABLE_STARTUP_ANIMATION
    Animation startupSegment(FirmwarePlaybackRole role) const;
    bool playStartup(const Animation *sequence, uint8_t count);
#endif
#if ENABLE_APPEARANCE_SELECTION
    bool needsStartupSpecies() const { return runtime.startupSpeciesCount && !pet.isFirstLaunchComplete(); }
#else
    static constexpr bool needsStartupSpecies() { return false; }
#endif

    Pet &pet;
    Renderer &renderer;
    AssetResources &resources;
    AppearanceLoader &appearanceLoader;
    AppFlowController flow;
    PetClock petClock;
    uint32_t latestRtcSeconds = 0;
    bool dirtySelect = true;
    bool cheatEvolutionPending = false;
    bool pendingFirstStartCompletion = false;
    bool initialized = false;
    uint32_t activeIdleButtonsOffset = 0;
    PetSaveController petSaves;
    AnimationController animations{renderer, resources};
    enum class EvolutionResult : uint8_t { NoChange, InProgress, Completed, Failed, FatalFailure };
    enum class EvolutionPhase : uint8_t { Idle, Source, Target };
    EvolutionPhase evolutionPhase = EvolutionPhase::Idle;
    AppearanceSelection evolutionTarget = {};
    bool evolutionFromAction = false;
    EvolutionResult beginEvolution(bool pending);
    EvolutionResult updateEvolution(PlaybackResult playback);
    EvolutionResult commitEvolution(bool playTarget = true);
    EvolutionResult finishEvolution();
    EvolutionResult evolutionPlaybackFailure() const;
    bool playEvolution(AssetData::AnimationRef ref, uint8_t count);
    RuntimeContract runtime = {};
    PetBehaviorRuntime petBehaviorRuntime{runtime.behavior, pet, animations, resources
#if ENABLE_COLLECTION_GAME_EVENTS
        , runtime.table
#endif
    };
    PetSession petSession;
    uint8_t nextStatusSetIndex = 0;
    bool showingSaveWarning = false;
    uint16_t saveWarningAt = 0;
    void warnOnSaveFailure(PetSaveResult result);
    CommandController commands;
    LayoutRenderer layout{renderer, resources, commands};
#if ENABLE_PROJECT_MENUS
    ProjectMenuSession projectMenu{renderer, resources, runtime.table.assetManifest};
    void confirmProjectMenu();
#endif
#if ENABLE_COLLECTION_CATALOG
    CollectionCatalog collectionCatalog{pet, renderer, resources, runtime.table};
    bool collectionSavePending = false;
#endif
#if ENABLE_APPEARANCE_SELECTION
    AppearanceSelectionController appearanceSelection{renderer, appearanceLoader, layout};
#endif
#if HAS_MINIGAME_STATE
    Minigames games{};
#endif
#if HAS_MINIGAMES
    void resetMinigames();
#endif

#if ENABLE_SHOP
    ShopSession shop{pet, petSaves, petSession, renderer, resources, runtime.behavior
#if ENABLE_COLLECTION_GAME_EVENTS
        , runtime.table
#endif
    };
    bool shopEvolutionPending = false;
    bool prepareShopProgress(bool &changed) override { return shop.arrive(changed); }
    void finishShopPlayback(bool restoreDisplay = false);
#endif
#if ENABLE_STAT_EVENTS
    uint16_t statEventPages[kMaxStatEventPages] = {};
    AppearanceSelection committedEvolution = {};
    uint8_t statEventPageCount = 0;
    uint8_t statEventPage = 0;
    StatEventPage statEventPresentation;
    unsigned long statEventPageStarted = 0;
    bool playingCommittedEvolution = false;
#if ENABLE_EVENT_LINKS
    uint8_t optionIndex = 0;
    uint8_t optionFrame = 0;
    bool showingOptions = false;
    bool showOption();
#endif
    bool hasQueuedStatEvents() const {
#if ENABLE_EVENT_LINKS
        if (showingOptions || pet.progress().options) return true;
#endif
        return statEventPageCount || committedEvolution.speciesSlot;
    }
    bool statEventsActive() const { return runtime.statEvents.statEventTriggerCount != 0
#if ENABLE_EVENT_LINKS
        || runtime.statEvents.linkCount
#endif
        ; }
    bool settleStatMutation(const StatMutation &mutation);
    bool presentStatEvents(unsigned long now);
    bool redrawStatEvents();
    void clearStatEventPresentation();
#else
    static constexpr bool hasQueuedStatEvents() { return false; }
    static constexpr bool statEventsActive() { return false; }
#endif
#if ENABLE_DEATH
    bool deathPresented = false;
    bool deathSavePending = false;
    unsigned long deathSaveRetryAt = 0;
    bool enterDeathIfNeeded(bool persisted = false);
    void retryDeathSave();
#else
    bool enterDeathIfNeeded(bool = false) { return isDead(); }
    void retryDeathSave() {}
#endif
    bool configureActiveAppearance(uint8_t speciesSlot, uint8_t outfitSlot) override;
    bool activateLoadedAppearance() override;
    AppearanceChangeResult enterSpecies(uint8_t speciesSlot, uint8_t entryOutfitSlot);
    AppearanceChangeResult commitPendingSpecies(uint8_t speciesSlot, uint8_t outfitSlot);
    void refreshBaseAnimation(bool preparingStartup = false);
    PlaybackTickResult tickPlayback(unsigned long now, void (*clearPanel)() = nullptr);
    bool continuePendingAction();
    void synchronizePlaybackClock();
    bool completePlaybackTick(const PlaybackTickResult &playbackResult);
    void redrawForeground(RedrawMode mode);
    void renderActiveFrame(unsigned long now, bool wake, void (*clearPanel)() = nullptr);
    bool updateExclusiveForeground();
#if HAS_MINIGAMES
    bool updateMinigame(bool confirmPending);
#else
    static constexpr bool updateMinigame(bool) { return false; }
#endif
    bool foregroundHoldsPetClock() const;
#if ENABLE_PROJECT_MENUS || ENABLE_SHOP || ENABLE_COLLECTION_CATALOG
    void prepareStaticForeground();
    void leaveStaticForeground(bool restoreBase);
#endif
#if ENABLE_SHOP || ENABLE_COLLECTION_CATALOG
    bool foregroundPlayback = false;
    bool tickForegroundPlayback();
    bool startForegroundPlayback(AssetData::AnimationRef reference, uint8_t version = 0);
#endif
    void handleKey(ForegroundKey key);
    PetBehaviorActionResult executeCommand(CommandBinding command);
    bool queueStatusAnimation();
#if ENABLE_COMMAND_PREDICT
    bool canPredict() const;
    bool startPrediction();
#endif
    enum class Settlement : uint8_t { GuessOutcome, InstructionCompletion, DailyProgress };
    EvolutionResult settleMutation(Settlement source);
    void enterCommandForeground(CommandBinding command);
    // Returns clock consumption; blocked or fatal work consumes no backlog.
    uint32_t settlePetDays(uint32_t dueDays);
    EvolutionResult handleEvolution(bool fromPendingAction = false);
    void handleEvolutionResult(EvolutionResult result);
    // State-only: prepare runs before display initialization.
    void enterFatalState();
    void enterRuntimeFatal();
    bool beginStartupAnimation();
    void handlePlaybackResult(PlaybackResult playbackResult);
    void completeFirstStartIfReady(const PlaybackTickResult &playbackResult);
    void enterCommand();
    bool finishStartup();
#if ENABLE_EVENT_LINKS
    bool resumeLinkedEvent();
    void runStartupStep(uint8_t action, bool first);
#else
    static constexpr bool resumeLinkedEvent() { return false; }
#endif
#if ENABLE_APPEARANCE_SELECTION
    void confirmStartupSpecies();
#endif
    void cancelForeground();
    bool persistPetMutation(bool resolveUnlocks);
#if ENABLE_COLLECTION_CATALOG
    bool finishCollectionSave(PetSaveResult result);
#endif
#if ENABLE_GUESS_GAME
    bool canGuess() const;
    void startGuess();
    void updateGuess();
    void chooseGuess(bool right);
    void presentGuessPrompt();
    void recoverGuessPlayback();
    bool applyGuessOutcome(PetBehaviorGuessOutcome outcome);
#endif
};
