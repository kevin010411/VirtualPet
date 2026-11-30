#include "game/InstructionResponse.h"

#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
void InstructionResponse::start(const InstructionResponseSettings &configuration, RandomBelow source)
{
    settings = configuration;
#if ENABLE_TRAINING_COURSES
    courseSettings.mode = TrainingMode::None;
#endif
    begin(source);
    nextRound();
}

void InstructionResponse::nextRound()
{
    const uint32_t total = static_cast<uint32_t>(settings.targetWeights[0]) +
                           settings.targetWeights[1] + settings.targetWeights[2];
    uint32_t draw = random(total);
    target = 0;
    for (; target < 2; ++target)
    {
        if (draw < settings.targetWeights[target]) break;
        draw -= settings.targetWeights[target];
    }
    noGo = settings.noGoEnabled && random(static_cast<uint32_t>(settings.typeWeights[0]) + settings.typeWeights[1]) >= settings.typeWeights[0];
    positions[0] = 0;
    positions[1] = 1;
    positions[2] = 2;
    for (uint8_t count = 3; count > 1; --count)
    {
        const uint8_t other = static_cast<uint8_t>(random(count));
        const uint8_t value = positions[count - 1];
        positions[count - 1] = positions[other];
        positions[other] = value;
    }
    hit = false;
    wrong = false;
    anyInput = false;
    visualReady = false;
    feedbackAnimation = false;
    feedbackAnimationDone = false;
    state = Phase::Preparing;
}

void InstructionResponse::ready(uint32_t now, uint8_t held)
{
    heldButtons = held;
    if (state == Phase::Feedback && !visualReady) began = now;
    visualReady = true;
    if (state == Phase::Preparing && held == 0 && !inputPending)
    {
        began = now;
        state = Phase::Answer;
    }
}

void InstructionResponse::classicInput(uint8_t pressed, uint32_t timestamp)
{
    if (state == Phase::Preparing && visualReady && heldButtons == 0 && !inputPending)
    {
        began = timestamp;
        state = Phase::Answer;
    }
    if (state != Phase::Answer || static_cast<uint32_t>(timestamp - began) >= settings.answerMs)
        return;
    for (uint8_t position = 0; position < 3; ++position)
        if (pressed & (1 << position))
        {
            anyInput = true;
            if (positions[position] == target) hit = true;
            else wrong = true;
        }
}

void InstructionResponse::updateClassic(uint32_t now)
{
    if (state == Phase::Preparing && visualReady && heldButtons == 0 && !inputPending)
        ready(now, 0);
    if (state == Phase::Answer && static_cast<uint32_t>(now - began) >= settings.answerMs)
    {
        if (inputPending && static_cast<uint32_t>(pendingAt - began) < settings.answerMs) return;
        // Resolve a pending exit before revealing the answer or advancing.
        if (gesture && static_cast<uint32_t>(gestureBegan - began) < settings.answerMs)
            return;
        recordAnswer(noGo ? !anyInput : hit && (!settings.hard || !wrong));
        state = Phase::Feedback;
        visualReady = false;
    }
    else if (state == Phase::Feedback && visualReady &&
             (feedbackAnimation ? feedbackAnimationDone : static_cast<uint32_t>(now - began) >= settings.feedbackMs))
    {
        if (gesture || inputPending)
            return;
        if (completed == settings.roundCount)
            state = Phase::Finished;
        else
            nextRound();
    }
}
#endif

#if ENABLE_INSTRUCTION_RESPONSE || ENABLE_TRAINING_COURSES
void InstructionResponse::begin(RandomBelow source)
{
    random = source;
    completed = 0;
    results = 0;
    heldButtons = 7;
    hit = completionTaken = gesture = inputPending = false;
}

void InstructionResponse::recordAnswer(bool correct)
{
    hit = correct;
    if (hit) results |= 1UL << completed;
    ++completed;
}

void InstructionResponse::cancel()
{
    state = Phase::Cancelled;
    if (trainingMode() == TrainingMode::None) completed = 0;
}

bool InstructionResponse::consumeCompletion(uint32_t &mask, uint8_t &count)
{
    if (state != Phase::Finished || completionTaken) return false;
    mask = results;
    count = completed;
    completionTaken = true;
    if (trainingMode() != TrainingMode::None) state = Phase::Cancelled;
    return true;
}

void InstructionResponse::input(uint8_t held, uint8_t pressed, uint32_t now)
{
    heldButtons = held;
    const bool previousGesture = gesture;
    gesture = (held & 5) == 5;
    if (gesture && !previousGesture) gestureBegan = now;
    if (previousGesture && !gesture && now - gestureBegan >= 1000) { cancel(); return; }
#if ENABLE_TRAINING_COURSES
    if (trainingMode() != TrainingMode::None)
    {
        if (!gesture && !previousGesture) courseInput(pressed, now);
        return;
    }
#endif
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    classicInput(pressed, now);
#endif
}

void InstructionResponse::update(uint32_t now)
{
    if (!active()) return;
    if (gesture && now - gestureBegan >= 1000)
    {
        if (!(inputPending && (pendingRaw & 5) != 5 && pendingAt - gestureBegan < 1000)) cancel();
        return;
    }
#if ENABLE_TRAINING_COURSES
    if (trainingMode() != TrainingMode::None)
    {
        if (!gesture) updateCourse(now);
        return;
    }
#endif
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    updateClassic(now);
#endif
}
#endif
