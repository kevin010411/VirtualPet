#ifndef APP_FLOW_CONTROLLER_H
#define APP_FLOW_CONTROLLER_H

#include <Arduino.h>
#include "common/AppProfile.h"

enum class AppStage : uint8_t
{
    Startup = 1,
    Command,
    MinigameExit,
    Battery,
    FatalError,
    Appearance,
    Collection,
    Evolution,
    Shop,
    Menu,
    Guess,
    Predict,
    Instruction,
    Capture,
    StartupPending,
};

enum class AppOverlay : uint8_t { Battery, Evolution };

class AppFlowController
{
public:
    AppStage stage() const { return currentStage; }
    bool is(AppStage stage) const { return currentStage == stage; }
    void enter(AppStage stage) { currentStage = stage; }
    bool isMinigame() const
    {
        return is(AppStage::MinigameExit) || (currentStage >= AppStage::Guess && currentStage <= AppStage::Capture);
    }
    bool allowsPetTime() const;
    bool holdsPetClock() const;
    bool allowsMenuNavigation() const;
    bool deferStartupForBattery()
    {
        if (!is(AppStage::Battery)) return false;
        stageBeforeBattery = AppStage::StartupPending;
        return true;
    }
    void suspend(AppOverlay overlay);
    void resume(AppOverlay overlay);

private:
    AppStage &interruptedBy(AppOverlay overlay)
    {
        return overlay == AppOverlay::Battery ? stageBeforeBattery : stageBeforeEvolution;
    }
    AppStage currentStage = AppStage::Command;
    AppStage stageBeforeBattery = AppStage::Command;
    AppStage stageBeforeEvolution = AppStage::Command;
};

#endif // APP_FLOW_CONTROLLER_H
