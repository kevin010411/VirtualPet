#include "controller/Game.h"
#include "animation/AnimationController.h"
#include "controller/StatusSetContract.h"
#include "display/Renderer.h"
#include "pet/Pet.h"
#include "pet/PetBehaviorRuntime.h"
#include "pet/PetBehaviorStatSlot.h"

bool Game::queueStatusAnimation()
{
    const auto *set = runtime.statusSets.select(nextStatusSetIndex);
    if (!set) return false;
    const auto stats = pet.statSnapshot();
    const auto values = makeRuntimeValueContext(stats.customStats, activePetBehaviorStatMask(runtime.behavior), stats.stage_days);
    Animation animation = Animation::complete(set->animation, 1, FirmwarePlaybackRole::Status);
    if (!statusVersion(*set, values, runtime.behavior.stateFor(stats), animation.versionIndex)) return false;
    return animations.replace(AnimationSequence(&animation, 1)) == PlaybackResult::Accepted;
}

PetBehaviorActionResult Game::executeCommand(CommandBinding command)
{
    auto action = PetBehaviorActionResult::Rejected;
#if ENABLE_PROJECT_MENUS
    const bool menu = flow.is(AppStage::Menu);
#endif
    bool resourceError = false;
    switch (command.kind)
    {
    case CommandResultKind::UserAction:
    {
        const uint32_t previousDays = pet.stageDays();
        action = petBehaviorRuntime.executeAction(command.parameter);
        if (action == PetBehaviorActionResult::AwaitingCompletion) command.kind = CommandResultKind::Playback;
        else if (action == PetBehaviorActionResult::Rejected || action == PetBehaviorActionResult::ResourceReadFailed)
            command.kind = CommandResultKind::None;
        else cheatEvolutionPending |= pet.stageDays() != previousDays;
        resourceError = action == PetBehaviorActionResult::AppliedAnimationMissing ||
                        action == PetBehaviorActionResult::ResourceReadFailed;
        break;
    }
    case CommandResultKind::Status:
        resourceError = !queueStatusAnimation();
        command.kind = CommandResultKind::Playback;
        break;
    case CommandResultKind::AdvanceDay:
        if (!runtime.behavior.manualDays) command.kind = CommandResultKind::None;
        break;
#if ENABLE_COMMAND_PREDICT
    case CommandResultKind::Predict:
        if (!canPredict()) command.kind = CommandResultKind::None;
        break;
#endif
#if ENABLE_GUESS_GAME
    case CommandResultKind::Guess:
        if (!canGuess()) command.kind = CommandResultKind::None;
        break;
#endif
    default:
        break;
    }

#if ENABLE_PROJECT_MENUS
    const bool keepMenu = menu && (command.kind == CommandResultKind::Collection || command.kind == CommandResultKind::None);
    if (menu && !keepMenu)
    {
        projectMenu.close();
        enterCommand();
    }
#endif
    if (!enterDeathIfNeeded(command.kind == CommandResultKind::UserAction))
    {
        if (resourceError) renderer.showResourceError();
        if (command.kind == CommandResultKind::UserAction)
        {
            if (!statEventsActive())
                refreshBaseAnimation();
        }
        else if (command.kind != CommandResultKind::None)
            enterCommandForeground(command);
    }
#if ENABLE_PROJECT_MENUS
    if (keepMenu) return action;
    if (menu) requestFullRedraw();
#endif
    synchronizePlaybackClock();
    return action;
}
