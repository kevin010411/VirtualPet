#pragma once

#include "game/InstructionResponse.h"
#include "game/TrainingCourse.h"

#if ENABLE_INSTRUCTION_RESPONSE
class Renderer;
class AssetResources;
struct InstructionRuntimeSettings;
struct RuntimePlaybackConfig;
struct TrainingRuntimeCourse;

class InstructionPresentation : private InstructionResponse
{
public:
    void start(Renderer &renderer, AssetResources &resources, const InstructionRuntimeSettings &config,
               const RuntimePlaybackConfig &playback, const TrainingRuntimeCourse *training);
    void update();
    using InstructionResponse::cancel;
    using InstructionResponse::active;
    using InstructionResponse::input;
    using InstructionResponse::pendingInput;
    bool consumeCompletion(uint32_t &mask, uint8_t &count, TrainingMode &trainingMode);

private:
#if ENABLE_TRAINING_COURSES
    bool renderCourse();
    const TrainingRuntimeCourse *activeTraining = nullptr;
#endif
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    InstructionResponse::Phase drawnPhase = InstructionResponse::Phase::Idle;
    AssetResources *instructionResources = nullptr;
    const RuntimePlaybackConfig *instructionPlayback = nullptr;
    const InstructionRuntimeSettings *instructionConfig = nullptr;
    uint8_t promptVersion = 0;
    uint32_t frameAt = 0, frameMs = 167;
    bool render();
#endif
    Renderer *instructionRenderer = nullptr;
};
#endif
