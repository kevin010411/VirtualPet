#include "controller/CommandExecutor.h"

#include "pet/Pet.h"
#include "controller/StatusSetContract.h"
#include "controller/StatusSetSelection.h"
#include "pet/PetBehaviorRuntime.h"
#include "pet/PetBehaviorStatSlot.h"
#include "pet/PetBehaviorTypes.h"
#include "common/FirmwareRandom.h"
#if ENABLE_COMMAND_PREDICT
#include "game/PredictGame.h"
#endif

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

CommandExecutor::CommandExecutor(
    const Pet &petRef,
    AnimationController &animationsRef,
    PetBehaviorRuntime &petBehaviorRuntimeRef)
    : pet(petRef),
      animations(animationsRef),
      petBehaviorRuntime(petBehaviorRuntimeRef)
{
}

CommandResult CommandExecutor::execute(const CommandController &commands)
{
    return execute(commands.selectedCommand());
}

#if ENABLE_PROJECT_MENUS
CommandResult CommandExecutor::executeSystemCommand(RuntimeSystemCommandId command)
{
    const auto *binding = findCompiledSystemCommand(command);
    return binding ? execute(*binding) : CommandResult{};
}

CommandResult CommandExecutor::executeUserAction(uint8_t actionSlot)
{
    return execute({CommandResultKind::UserAction, actionSlot});
}
#endif

CommandResult CommandExecutor::execute(CommandBinding binding)
{
    CommandResult result = {};
    result.kind = binding.kind;
    switch (binding.kind)
    {
    case CommandResultKind::UserAction:
    {
        const auto action = petBehaviorRuntime.executeAction(binding.parameter);
        if (action == PetBehaviorActionResult::AwaitingCompletion)
            result.kind = CommandResultKind::Playback;
        else if (action == PetBehaviorActionResult::Rejected || action == PetBehaviorActionResult::ResourceReadFailed)
            result.kind = CommandResultKind::None;
        result.resourceError = action == PetBehaviorActionResult::AppliedAnimationMissing ||
            action == PetBehaviorActionResult::ResourceReadFailed;
        break;
    }
    case CommandResultKind::Status:
        result.kind = CommandResultKind::Playback;
        result.resourceError = !queueStatusSetsAnimation();
        break;
    case CommandResultKind::AdvanceDay:
        if (!manualDays) result.kind = CommandResultKind::None;
        break;
#if ENABLE_COMMAND_PREDICT
    case CommandResultKind::Predict:
        if (!PredictGame::canStart(animations)) result.kind = CommandResultKind::None;
        break;
#endif
#if ENABLE_GUESS_GAME
    case CommandResultKind::Guess:
        if (!canPlayGuessItemGame()) result.kind = CommandResultKind::None;
        break;
#endif
#if ENABLE_TRAINING_COURSES
    case CommandResultKind::Instruction:
        result.trainingMode = static_cast<TrainingMode>(binding.parameter);
        break;
#endif
#if ENABLE_PROJECT_MENUS
    case CommandResultKind::Menu:
        result.menuSlot = binding.parameter;
        break;
#endif
    default:
        break;
    }
    return result;
}

void CommandExecutor::configureRuntimeContract(const StatusSetsConfig &sets, const PetBehaviorConfig &behavior)
{
    statusSets = &sets;
    activeStatMask = activePetBehaviorStatMask(behavior);
    manualDays = behavior.manualDays;
}

bool CommandExecutor::queueStatusSetsAnimation()
{
    if (statusSets == nullptr)
        return false;
    uint8_t selectedSetIndex = 0;
#if ENABLE_SEQUENTIAL_STATUS_SET_SELECTION
    const uint8_t setCount = statusSets->count;
    if (setCount == 0)
        return false;
    selectedSetIndex = static_cast<uint8_t>(nextStatusSetIndex % setCount);
    nextStatusSetIndex = static_cast<uint8_t>((selectedSetIndex + 1) % setCount);
#else
    if (!selectStatusSetIndex(statusSets->count, firmwareStatusSetIndex, selectedSetIndex))
        return false;
#endif
    const StatusSetConfig &set = statusSets->sets[selectedSetIndex];
    const PetStatSnapshot stats = pet.statSnapshot();
    const ActivePetState activePetState = petBehaviorRuntime.activePetState(stats);
    const StatusValueContext valueContext = {
        stats, activeStatMask, activePetState};
    StatusSetResolution resolution = {};
    if (!resolveStatusSet(set, statusValueFromSnapshot, &valueContext, resolution))
        return false;

    // The exporter guarantees version completeness; only resolve the selected
    // version when playback accesses its SD resource.
    if (!resolution.playOnce)
        return false;
    Animation animation = Animation::complete(
        resolution.animation, 1, FirmwarePlaybackRole::Status);
    animation.versionIndex = resolution.versionIndex;
    return animations.replace(AnimationSequence(&animation, 1)) ==
           PlaybackResult::Accepted;
}

#if ENABLE_GUESS_GAME
bool CommandExecutor::canPlayGuessItemGame() const
{
    const FirmwarePlaybackRole requiredResults[] = {
#if ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT
        FirmwarePlaybackRole::GuessLL,
        FirmwarePlaybackRole::GuessRR,
        FirmwarePlaybackRole::GuessWin,
        FirmwarePlaybackRole::GuessLoss};
#else
        FirmwarePlaybackRole::GuessLL,
        FirmwarePlaybackRole::GuessLR,
        FirmwarePlaybackRole::GuessRL,
        FirmwarePlaybackRole::GuessRR};
#endif
    if (!animations.hasAnimations(requiredResults, sizeof(requiredResults) / sizeof(requiredResults[0])))
        return false;

    return animations.hasAnimation(FirmwarePlaybackRole::GuessStart) ||
           animations.hasAnimation(FirmwarePlaybackRole::GuessItem1);
}
#endif
