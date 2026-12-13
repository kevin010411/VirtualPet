#ifndef GAME_H
#define GAME_H

#include <Arduino.h>
#include <memory>
#include "controller/AppFlowController.h"
#include "animation/Animation.h"
#include "appearance/AppearanceLoader.h"
#include "appearance/AppearanceLoader.h"
#include "pet/PetSaveController.h"
#include "resources/RuntimeContractLoader.h"
#include "pet/PetSession.h"
#if ENABLE_GUESS_GAME || ENABLE_COMMAND_PREDICT || ENABLE_INSTRUCTION_RESPONSE || ENABLE_CAPTURE_GAME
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

class AnimationController;
class CommandController;
class LayoutRenderer;
class AppearanceSelectionController;
class Pet;
class PetBehaviorRuntime;
enum class PetBehaviorGuessOutcome : uint8_t;
class PetStorage;
class Renderer;
class AssetResources;
class CollectionCatalog;

class Game : private PetSessionHost
#if ENABLE_CAPTURE_GAME
           , private CaptureOutcomeHost
#endif
{
public:
    Game(Pet &pet, PetStorage &petStorage, Renderer &renderer, AssetResources &resources, AppearanceLoader &appearanceLoader);
    ~Game();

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
    void startBatteryAnimation();
    void endBatteryAnimation();
    void updateBatteryAnimation(unsigned long now);

#if ENABLE_INSTRUCTION_RESPONSE
    bool capturesInstructionInput() const;
    void instructionInput(uint8_t held, uint8_t pressed, uint32_t timestamp);
    void instructionPending(bool pending, uint32_t at, uint8_t raw);
#endif
    void OnLeftKey() { handleKey(ForegroundKey::Previous); }
    void OnRightKey() { handleKey(ForegroundKey::Next); }
    void OnConfirmKey() { handleKey(ForegroundKey::Confirm); }
    bool canReturnHome() const;
    void OnReturnHome();
#if ENABLE_CAPTURE_GAME
    bool isCaptureActive() const;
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
    enum class RedrawMode : uint8_t { Deferred, Wake };

    static constexpr unsigned long startupSegmentMs = 2000;

    Pet &pet;
    Renderer &renderer;
    AssetResources &resources;
    AppearanceLoader &appearanceLoader;
    AppFlowController flow;
    RuntimeContract runtime = {};
    uint32_t activeIdleButtonsOffset = 0;
    PetSaveController petSaves;
    std::unique_ptr<AnimationController> animations;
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
    std::unique_ptr<PetBehaviorRuntime> petBehaviorRuntime;
    PetSession petSession;
    uint8_t nextStatusSetIndex = 0;
    std::unique_ptr<CommandController> commands;
    std::unique_ptr<LayoutRenderer> layout;
#if ENABLE_PROJECT_MENUS
    ProjectMenuSession projectMenu;
    void confirmProjectMenu();
#endif
#if ENABLE_COLLECTION_CATALOG
    std::unique_ptr<CollectionCatalog> collectionCatalog;
    bool collectionSavePending = false;
#endif
#if ENABLE_APPEARANCE_SELECTION
    std::unique_ptr<AppearanceSelectionController> appearanceSelection;
#endif
#if ENABLE_GUESS_GAME || ENABLE_INSTRUCTION_RESPONSE || ENABLE_CAPTURE_GAME
    std::unique_ptr<Minigames> games;
#endif
#if ENABLE_GUESS_GAME || ENABLE_COMMAND_PREDICT || ENABLE_INSTRUCTION_RESPONSE || ENABLE_CAPTURE_GAME
    void resetMinigames();
#endif

#if ENABLE_SHOP
    ShopSession shop;
    bool shopEvolutionPending = false;
    bool prepareShopProgress(bool &changed) override { return shop.arrive(changed); }
    void finishShopPlayback(bool restoreDisplay = false);
#endif
    PetClock petClock;
    uint32_t latestRtcSeconds = 0;
    bool clockStarted = false;
    // Settle one event boundary before skipping a stable catch-up interval.
    bool catchUpPrimed = false;
    bool dirtySelect = true;
    bool cheatEvolutionPending = false;
    bool pendingFirstStartCompletion = false;
    bool initialized = false;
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
        if (showingOptions) return true;
#endif
        return statEventPageCount || committedEvolution.speciesSlot;
    }
    bool statEventsActive() const { return runtime.statEvents.statEventTriggerCount != 0
#if ENABLE_EVENT_LINKS
        || runtime.statEvents.linkCount
#endif
        ; }
    bool settleStatMutation(const PetStatSnapshot &after, uint8_t actionSlot, bool daily);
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
    void executeCommand(CommandBinding command);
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
    bool startupSequenceActive = false;
    void runStartupStep(uint8_t action);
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

#endif // GAME_H
