#pragma once

#include "common/AppProfile.h"
#include <stdint.h>

enum class TrainingMode : uint8_t { None, Timing, OrderedMemory, Matching };

#if ENABLE_TRAINING_COURSES
constexpr uint8_t kOrderedMemoryScreenFrames = 5;
constexpr uint8_t kOrderedMemoryRecallCells = 5;
constexpr uint8_t kOrderedMemoryAnswerChoices = 3;
constexpr uint8_t kOrderedMemoryArtworkFrames =
    kOrderedMemoryScreenFrames + kOrderedMemoryRecallCells * kOrderedMemoryAnswerChoices;

struct TrainingCourseSettings
{
    TrainingMode mode = TrainingMode::None;
    uint8_t gateSlot = 255;
    uint8_t completionSlot = 0;
    uint8_t scoreSlot = 0;
    uint32_t gateValue = 0;
    uint8_t rounds = 0;
    uint8_t cueStart = 0;
    uint8_t cueEnd = 0;
    uint8_t passScore = 0;
    uint8_t frameCount = 0;
    uint16_t frameMs = 0;
    uint16_t cueMs = 0;
    bool usesHitFrames = false;
    uint8_t hitFrames[32] = {};
    bool customRecall = false;
    uint8_t recallPositions[kOrderedMemoryRecallCells][2] = {};

    bool hasAnswerArtwork() const
    {
        return mode == TrainingMode::OrderedMemory && frameCount == kOrderedMemoryArtworkFrames;
    }
};

#endif
