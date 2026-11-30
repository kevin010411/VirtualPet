#include "controller/AppFlowController.h"

bool AppFlowController::allowsPetTime() const
{
    return is(AppStage::Command) || isMinigame() || is(AppStage::Appearance) || is(AppStage::Evolution);
}

bool AppFlowController::holdsPetClock() const
{
    return is(AppStage::Menu) || is(AppStage::Shop) || is(AppStage::Collection);
}

bool AppFlowController::allowsMenuNavigation() const
{
    return is(AppStage::Command) || is(AppStage::Appearance) || is(AppStage::Collection) ||
           is(AppStage::Shop) || is(AppStage::Menu);
}

void AppFlowController::suspend(AppOverlay overlay)
{
    const auto stage = overlay == AppOverlay::Battery ? AppStage::Battery : AppStage::Evolution;
    if (is(stage) || is(AppStage::Battery) || is(AppStage::FatalError)) return;
    interruptedBy(overlay) = currentStage;
    enter(stage);
}

void AppFlowController::resume(AppOverlay overlay)
{
    const auto stage = overlay == AppOverlay::Battery ? AppStage::Battery : AppStage::Evolution;
    if (is(stage)) enter(interruptedBy(overlay));
}
