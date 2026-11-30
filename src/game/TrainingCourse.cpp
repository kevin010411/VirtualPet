#include "game/InstructionResponse.h"

#if ENABLE_TRAINING_COURSES
void InstructionResponse::startCourse(const TrainingCourseSettings &configuration, RandomBelow source)
{
    courseSettings = configuration;
    begin(source);
    score = shown = 0;
    recentChoices = 0;
    armed = false;
    remainingTools = 0;
    if (courseSettings.mode == TrainingMode::OrderedMemory)
    {
        for (uint8_t index = 0; index < courseSettings.rounds; ++index)
            sequence[index] = index < 3 && courseSettings.rounds >= 3 ? index : random(3);
        for (uint8_t length = courseSettings.rounds; length > 1; --length)
        {
            const auto index = random(length);
            const auto flag = sequence[index];
            sequence[index] = sequence[length - 1];
            sequence[length - 1] = flag;
        }
        enter(Phase::Prompt, sequence[0], courseSettings.cueMs);
        return;
    }
    beginQuestion();
}

void InstructionResponse::enter(Phase next, uint8_t nextFrame, uint16_t duration)
{
    state = next;
    frame = nextFrame;
    interval = duration;
    redraw = true;
}

void InstructionResponse::beginQuestion()
{
    if (courseSettings.mode == TrainingMode::Timing)
    {
        frame = 0;
        enter(Phase::Prompt, frame, inCue() ? courseSettings.cueMs : courseSettings.frameMs + random(260));
        return;
    }
    const uint8_t toolCount = courseSettings.frameCount / 3;
    if (!remainingTools) remainingTools = (1U << toolCount) - 1;
    uint8_t count = 0;
    for (uint8_t tool = 0; tool < toolCount; ++tool)
        if (remainingTools & (1U << tool)) ++count;
    auto pick = random(count);
    uint8_t tool = 0;
    for (;; ++tool)
        if ((remainingTools & (1U << tool)) && pick-- == 0) break;
    remainingTools &= ~(1U << tool);
    targetPosition = random(3);
    enter(Phase::Answer, tool * 3 + targetPosition);
}

void InstructionResponse::courseInput(uint8_t pressed, uint32_t now)
{
    if (redraw || !armed) return;
    if (courseSettings.mode == TrainingMode::Timing && state == Phase::Prompt && pressed == 2)
        answer(inCue() && !expired(now));
    else if (state == Phase::Answer && (pressed == 1 || pressed == 2 || pressed == 4))
    {
        const uint8_t choice = pressed == 4 ? 2 : pressed >> 1;
        if (courseSettings.mode == TrainingMode::Matching)
            answer(choice == targetPosition);
        else
        {
            recentChoices = (recentChoices << 2) | choice;
            answer(choice == sequence[completed]);
        }
    }
}

void InstructionResponse::answer(bool correct)
{
    recordAnswer(correct);
    if (correct) ++score;
    enter(Phase::Feedback, frame, 280);
}

void InstructionResponse::updateCourse(uint32_t now)
{
    if (!armed && !heldButtons && !inputPending)
    {
        armed = true;
        began = now;
    }
    if (redraw || !armed || !expired(now) || inputPending) return;
    switch (state)
    {
    case Phase::Prompt:
        if (courseSettings.mode == TrainingMode::Timing)
        {
            if (frame + 1 == courseSettings.frameCount)
                answer(false);
            else
            {
                ++frame;
                enter(Phase::Prompt, frame, inCue() ? courseSettings.cueMs : courseSettings.frameMs);
            }
        }
        else if (frame != 4)
            enter(Phase::Prompt, 4, courseSettings.frameMs);
        else if (++shown == courseSettings.rounds)
            enter(Phase::Answer, 3);
        else
            enter(Phase::Prompt, sequence[shown], courseSettings.cueMs);
        break;
    case Phase::Feedback:
        if (heldButtons) break;
        if (completed == courseSettings.rounds)
            enter(Phase::Result, frame, 1400);
        else if (courseSettings.mode == TrainingMode::OrderedMemory)
            enter(Phase::Answer, 3);
        else
            beginQuestion();
        break;
    case Phase::Result:
        state = Phase::Finished;
        break;
    default:
        break;
    }
}

#endif
