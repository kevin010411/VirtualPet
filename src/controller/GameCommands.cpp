#include "controller/Game.h"
#include "animation/AnimationController.h"
#include "common/FirmwareRandom.h"
#include "controller/StatusSetContract.h"
#include "controller/StatusSetSelection.h"
#include "display/Renderer.h"
#include "pet/Pet.h"
#include "pet/PetBehaviorRuntime.h"
#include "pet/PetBehaviorStatSlot.h"

namespace
{
#if !ENABLE_SEQUENTIAL_STATUS_SET_SELECTION
uint8_t firmwareStatusSetIndex(uint8_t setCount)
{
    return static_cast<uint8_t>(FirmwareRandom::below(setCount));
}
#endif
struct StatusValueContext
{
    const PetStatSnapshot &stats;
    uint16_t activeStatMask;
    const ActivePetState &activePetState;
};

bool statusValueFromSnapshot(const StatusSetCondition &condition,
                             const void *context,
                             int64_t &value)
{
    if (context == nullptr)
        return false;
    const StatusValueContext &status = *static_cast<const StatusValueContext *>(context);
    if (condition.kind == StatusConditionKind::PetStatusAxis)
        return resolvePetStateStatusLevel(condition, status.activePetState, value);
    if (condition.kind != StatusConditionKind::RuntimeValue)
        return false;
    const auto runtimeValueContext = makeRuntimeValueContext(status.stats.customStats,
        status.activeStatMask, status.stats.stage_days);
    return resolveRuntimeValue(condition.valueId, runtimeValueContext, value);
}
} // namespace

bool Game::queueStatusAnimation()
{
    const auto &statusSets = runtime.statusSets;
    uint8_t selectedSetIndex = 0;
#if ENABLE_SEQUENTIAL_STATUS_SET_SELECTION
    const uint8_t setCount = statusSets.count;
    if (setCount == 0)
        return false;
    selectedSetIndex = static_cast<uint8_t>(nextStatusSetIndex % setCount);
    nextStatusSetIndex = static_cast<uint8_t>((selectedSetIndex + 1) % setCount);
#else
    if (!selectStatusSetIndex(statusSets.count, firmwareStatusSetIndex, selectedSetIndex))
        return false;
#endif
    const StatusSetConfig &set = statusSets.sets[selectedSetIndex];
    const PetStatSnapshot stats = pet.statSnapshot();
    const ActivePetState activePetState = petBehaviorRuntime->activePetState(stats);
    const StatusValueContext valueContext = {
        stats, activePetBehaviorStatMask(runtime.behavior), activePetState};
    StatusSetResolution resolution = {};
    if (!resolveStatusSet(set, statusValueFromSnapshot, &valueContext, resolution))
        return false;

    // The exporter guarantees version completeness; only resolve the selected
    // version when playback accesses its SD resource.
    Animation animation = Animation::complete(
        resolution.animation, 1, FirmwarePlaybackRole::Status);
    animation.versionIndex = resolution.versionIndex;
    return animations->replace(AnimationSequence(&animation, 1)) ==
           PlaybackResult::Accepted;
}

void Game::executeCommand(CommandBinding command)
{
#if ENABLE_PROJECT_MENUS
    const bool menu = flow.is(AppStage::Menu);
#endif
    bool resourceError = false;
    switch (command.kind)
    {
    case CommandResultKind::UserAction:
    {
        const uint32_t previousDays = pet.stageDays();
        const auto action = petBehaviorRuntime->executeAction(command.parameter);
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
        if (!PredictGame::canStart(*animations)) command.kind = CommandResultKind::None;
        break;
#endif
#if ENABLE_GUESS_GAME
    case CommandResultKind::Guess:
        if (!games->guess.canStart()) command.kind = CommandResultKind::None;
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
    if (keepMenu) return;
    if (menu) requestFullRedraw();
#endif
    synchronizePlaybackClock();
}
