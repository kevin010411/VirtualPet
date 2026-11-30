#pragma once

#include "game/InstructionResponseSettings.h"
#include "game/TrainingCourse.h"

#if ENABLE_INSTRUCTION_RESPONSE || ENABLE_TRAINING_COURSES
class Renderer;
class AssetResources;
struct RuntimeContract;
struct InstructionRuntimeSettings;
struct TrainingRuntimeCourse;

// Input masks follow screen positions: left=1, centre=2, right=4.
class InstructionResponse
{
public:
    enum class Phase : uint8_t { Idle, Preparing, Prompt, Answer, Feedback, Result, Finished, Cancelled };
    using RandomBelow = uint32_t (*)(uint32_t);
#if ENABLE_INSTRUCTION_RESPONSE
    void startScreen(const InstructionRuntimeSettings &settings, const TrainingRuntimeCourse *course);
    void updateScreen(Renderer &renderer, AssetResources &assets, const RuntimeContract &runtime);
#endif

#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    void start(const InstructionResponseSettings &settings, RandomBelow random);
    void ready(uint32_t now, uint8_t held);
    void waitForFeedbackAnimation() { feedbackAnimation = true; feedbackAnimationDone = false; }
    void finishFeedbackAnimation() { feedbackAnimationDone = true; }
    uint8_t itemAt(uint8_t position) const { return positions[position]; }
    uint8_t targetItem() const { return target; }
    bool isNoGo() const { return noGo; }
#endif
#if ENABLE_TRAINING_COURSES
    void startCourse(const TrainingCourseSettings &settings, RandomBelow random);
    void ready(uint32_t now) { redraw = false; began = now; }

    uint8_t frame = 0;
    uint8_t score = 0;
    uint16_t recentChoices = 0;
    bool redraw = false;
#endif
    void input(uint8_t held, uint8_t pressed, uint32_t now);
    void pendingInput(bool pending, uint32_t at, uint8_t raw)
    { inputPending = pending; pendingAt = at; pendingRaw = raw; }
    void update(uint32_t now);
    void cancel();
    bool consumeCompletion(uint32_t &mask, uint8_t &count);
    bool active() const { return state > Phase::Idle && state < Phase::Finished; }
    Phase phase() const { return state; }
    bool correct() const { return hit; }
    uint8_t completedRounds() const { return completed; }

    TrainingMode trainingMode() const
    {
#if ENABLE_TRAINING_COURSES
        return courseSettings.mode;
#else
        return TrainingMode::None;
#endif
    }
private:
    uint8_t heldButtons = 7;
    void begin(RandomBelow source);
    void recordAnswer(bool correct);
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    bool renderClassic(Renderer &renderer, AssetResources &assets, const RuntimeContract &runtime);
    Phase drawnPhase = Phase::Idle;
    uint32_t frameAt = 0, frameMs = 167;
    void nextRound();
    void classicInput(uint8_t pressed, uint32_t now);
    void updateClassic(uint32_t now);
    InstructionResponseSettings settings;
    uint8_t positions[3] = {0, 1, 2};
    uint8_t target = 0;
    bool noGo = false, wrong = false, anyInput = false, visualReady = false;
    bool feedbackAnimation = false, feedbackAnimationDone = false;
#endif
#if ENABLE_TRAINING_COURSES
#if ENABLE_INSTRUCTION_RESPONSE
    bool renderCourse(Renderer &renderer);
    const TrainingRuntimeCourse *activeCourse = nullptr;
#endif
    void beginQuestion();
    void enter(Phase next, uint8_t nextFrame, uint16_t duration = 0);
    void answer(bool correct);
    void courseInput(uint8_t pressed, uint32_t now);
    void updateCourse(uint32_t now);
    bool inCue() const
    {
        if (courseSettings.usesHitFrames)
            return (courseSettings.hitFrames[frame / 8] & (1U << (frame % 8))) != 0;
        return frame >= courseSettings.cueStart && frame < courseSettings.cueEnd;
    }
    bool expired(uint32_t now) const { return now - began >= interval; }
    TrainingCourseSettings courseSettings;
    uint8_t sequence[20] = {};
    uint8_t shown = 0, targetPosition = 0;
    uint16_t remainingTools = 0, interval = 0;
    bool armed = false;
#endif
    RandomBelow random = nullptr;
    Phase state = Phase::Idle;
    uint32_t began = 0, gestureBegan = 0, pendingAt = 0, results = 0;
    uint8_t completed = 0, pendingRaw = 0;
    bool hit = false, completionTaken = false, gesture = false, inputPending = false;
};
#endif
