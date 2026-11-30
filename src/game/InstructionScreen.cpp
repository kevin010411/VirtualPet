#include "game/InstructionResponse.h"
#if ENABLE_INSTRUCTION_RESPONSE
#include "resources/AssetResources.h"
#include "display/Renderer.h"
#include "resources/RuntimeContract.h"
#include "common/FirmwareRandom.h"

void InstructionResponse::startScreen([[maybe_unused]] const InstructionRuntimeSettings &config, [[maybe_unused]] const TrainingRuntimeCourse *course)
{
#if ENABLE_TRAINING_COURSES
    if (course)
    {
        activeCourse = course;
        startCourse(course->settings, FirmwareRandom::belowWide);
        return;
    }
#endif
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    drawnPhase = Phase::Idle;
    auto settings = config.instructionSettings;
    settings.feedbackMs = 500;
    start(settings, FirmwareRandom::belowWide);
#endif
}

void InstructionResponse::updateScreen(Renderer &renderer, [[maybe_unused]] AssetResources &assets, [[maybe_unused]] const RuntimeContract &runtime)
{
    update(millis());
    if (!active()) return;
#if ENABLE_TRAINING_COURSES
    if (trainingMode() != TrainingMode::None)
    {
        if (!redraw || renderCourse(renderer)) return;
    }
    else
#endif
    {
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
        if (renderClassic(renderer, assets, runtime)) return;
#else
        return;
#endif
    }
    cancel();
    renderer.showResourceError();
}

#if ENABLE_TRAINING_COURSES
bool InstructionResponse::renderCourse(Renderer &renderer)
{
    const auto &settings = activeCourse->settings;
    const bool answerArtwork = settings.hasAnswerArtwork();
    if (phase() == Phase::Result)
        renderer.showTrainingResult(score, completedRounds(), score >= settings.passScore);
    else if (phase() == Phase::Feedback && !answerArtwork)
        renderer.showInstructionFeedback(correct());
    else
    {
        if (!renderer.ShowAnimationFrame(activeCourse->frames, 0, frame + 1,
                                         0, 0, 12, 128, 160))
            return false;
        if (answerArtwork && (phase() == Phase::Answer || phase() == Phase::Feedback))
        {
            const uint8_t patchSize = settings.customRecall ? 12 : 16;
            uint8_t cell = completedRounds() > kOrderedMemoryRecallCells ? kOrderedMemoryRecallCells : completedRounds();
            uint16_t choices = recentChoices;
            while (cell)
            {
                --cell;
                const uint8_t patch = cell * kOrderedMemoryAnswerChoices + (choices & 3) + 1;
                const uint8_t x = settings.customRecall ? settings.recallPositions[cell][0] : 18 + 19 * cell;
                const uint8_t y = settings.customRecall ? settings.recallPositions[cell][1] : 80;
                if (!renderer.ShowAnimationFrame(activeCourse->frames, 1, patch,
                                                 x, y, 4, patchSize, patchSize))
                    return false;
                choices >>= 2;
            }
        }
        else if (phase() == Phase::Answer && settings.mode == TrainingMode::OrderedMemory)
            renderer.showTrainingRecall(recentChoices, completedRounds());
    }
    ready(millis());
    return true;
}
#endif

#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
bool InstructionResponse::renderClassic(Renderer &renderer, AssetResources &assets, const RuntimeContract &runtime)
{
    const auto phase = InstructionResponse::phase();
    const uint32_t now = millis();
    const bool changed = drawnPhase != phase &&
        !(drawnPhase == InstructionResponse::Phase::Preparing && phase == InstructionResponse::Phase::Answer);
    const auto feedbackRole = correct() ? FirmwarePlaybackRole::InstructionCorrect :
                                                     FirmwarePlaybackRole::InstructionWrong;
    if (changed)
    {
        AssetData::AnimationRef prompt = {};
        if (phase == InstructionResponse::Phase::Preparing)
        {
            renderer.setAnimationArea(0, 0, 128, 128);
            renderer.clearInstructionOptions();
            for (uint8_t position = 0; position < 3; ++position)
                if (!renderer.ShowAnimationFrame(
                        runtime.instruction.instructionOptions[itemAt(position)],
                        0, 1, position * 43, 128, 12, 42, 32))
                    return false;
            prompt = runtime.playback.systemAnimations[
                static_cast<uint8_t>(isNoGo() ? FirmwarePlaybackRole::InstructionNoGo1 : FirmwarePlaybackRole::InstructionPrompt1) + targetItem()];
        }
        else if (phase == InstructionResponse::Phase::Feedback)
        {
            renderer.clearInstructionPromptTop();
            renderer.setAnimationArea(0, 32, 128, 96);
            prompt = runtime.playback.systemAnimations[static_cast<uint8_t>(feedbackRole)];
        }
        if (prompt.valid())
        {
            const auto promptVersion = static_cast<uint8_t>(FirmwareRandom::below(assets.versionCountFor(prompt)));
            frameMs = assets.frameIntervalFor(prompt, promptVersion, 167);
            if (phase == InstructionResponse::Phase::Feedback)
                waitForFeedbackAnimation();
            if (!renderer.setAnimation(prompt, promptVersion, phase == InstructionResponse::Phase::Feedback))
                return false;
            renderer.advanceAnimationFrame();
            if (renderer.animationFrameFailed())
                return false;
        }
        else if (phase == InstructionResponse::Phase::Feedback)
            renderer.showInstructionFeedback(correct());
        else
            return false;
        frameAt = millis();
        drawnPhase = phase;
        if (phase == InstructionResponse::Phase::Preparing || phase == InstructionResponse::Phase::Feedback)
            ready(millis(), heldButtons);
        return true;
    }
    drawnPhase = phase;
    const bool animated = phase != InstructionResponse::Phase::Feedback ||
        runtime.playback.systemAnimations[static_cast<uint8_t>(feedbackRole)].valid();
    if (animated && static_cast<uint32_t>(now - frameAt) >= frameMs)
    {
        const bool complete = renderer.advanceAnimationFrame();
        if (renderer.animationFrameFailed())
            return false;
        frameAt = millis();
        if (phase == InstructionResponse::Phase::Feedback && complete)
            finishFeedbackAnimation();
    }
    return true;
}
#endif
#endif
