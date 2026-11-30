#include <assert.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

#include "controller/StatusSetContract.h"
#include "controller/SystemCommandCatalog.h"
#include "appearance/RuntimeTableAppearance.h"
#include "appearance/SdAppearanceLoader.h"
#include "pet/PetBehaviorRuntimeRules.h"
#include "resources/RuntimeTableBehavior.h"
#include "game/InstructionResponse.h"

namespace AssetData
{
bool sameBundleId(const BundleId &left, const BundleId &right)
{
    for (uint8_t index = 0; index < sizeof(left.bytes); ++index)
        if (left.bytes[index] != right.bytes[index])
            return false;
    return true;
}

// Behavior fixtures do not mount asset packs. The complete SD-loader tests own
// physical pack resolution; this seam only makes the behavior reader linkable.
bool animationReferenceExists(BundleReader &, const AnimationRef &, uint8_t)
{
    return true;
}
} // namespace AssetData

BundleReader::BundleReader(SdFat *sd, uint8_t *scratch, size_t scratchSize)
    : sd_(sd), scratch_(scratch), scratchSize_(scratchSize)
{
}

bool BundleReader::configureBundle(const AssetData::BundleId &bundleId)
{
    bundleId_ = bundleId;
    bundleConfigured_ = true;
    return true;
}

const char *BundleReader::firstErrorResource() const
{
    return firstErrorResource_;
}

#include "resources/detail/RuntimeTableReader.h"
#include <stdio.h>
using namespace RuntimeTableInternal;
static bool memoryRead(void *context, uint32_t offset, uint8_t *output, size_t size)
{
    const auto &bytes=*static_cast<std::vector<uint8_t> *>(context);
    if (offset+size>bytes.size()) return false;
    memcpy(output,bytes.data()+offset,size);return true;
}
int main(int argc,char **argv)
{
    assert(argc==3);
    std::ifstream input(argv[1],std::ios::binary);assert(input);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(input)),{});
    Source source={&bytes,memoryRead,static_cast<uint32_t>(bytes.size())};
    AssetData::RuntimeManifest manifest={};assert(readRuntimeManifest(source,manifest));
    RuntimeContract config ={};
    assert(parseRuntimeTableBehavior(bytes.data(),bytes.size(),manifest,1,1,config));
#if ENABLE_TRAINING_COURSES
    if (strcmp(argv[2], "training-modes") == 0)
    {
        assert(bytes[4] == 44 && bytes[5] == 0);
        const RuntimeSystemCommandId commands[] = {
            RuntimeSystemCommandId::InstructionResponse, RuntimeSystemCommandId::InstructionResponseGame,
            RuntimeSystemCommandId::TrainingTiming, RuntimeSystemCommandId::OrderedMemory,
            RuntimeSystemCommandId::TrainingMatching,
        };
        for (uint8_t slot = 0; slot < sizeof(commands) / sizeof(commands[0]); ++slot)
            assert(config.buttons.buttons[slot].systemCommandId == commands[slot]);
        const auto *matching = config.instruction.trainingCourse(TrainingMode::Matching);
        const auto *memory = config.instruction.trainingCourse(TrainingMode::OrderedMemory);
        const auto *timing = config.instruction.trainingCourse(TrainingMode::Timing);
        assert(matching != nullptr && memory != nullptr && timing != nullptr);
        assert(config.instruction.trainingCourse(TrainingMode::None) == matching);
        assert(matching->settings.rounds == 3 && memory->settings.rounds == 5 && timing->settings.rounds == 4);
        assert(!matching->settings.customRecall && !timing->settings.customRecall);
        assert(memory->settings.customRecall && memory->settings.recallPositions[0][0] == 14 &&
               memory->settings.recallPositions[0][1] == 82);
        assert(matching->frames.valid() && memory->frames.valid() && timing->frames.valid());
        assert(matching->frames.animationId != memory->frames.animationId);
        assert(memory->frames.animationId != timing->frames.animationId);
        assert(timing->frames.animationId != matching->frames.animationId);
        PetStatSnapshot stats = {};
        for (uint8_t slot = 0; slot < kPetBehaviorSlotCount; ++slot)
            stats.customStats[slot] = config.behavior.stats[slot].initialValue;
        for (const auto *course : {matching, memory, timing})
        {
            const auto &settings = course->settings;
            assert(stats.customStats[settings.completionSlot] == 0);
            const auto before = stats;
            assert(applyPetBehaviorInstructionResults(config.behavior, config.instruction, 3, settings.rounds, settings.mode, stats));
            for (uint8_t slot = 0; slot < kPetBehaviorSlotCount; ++slot)
                assert(stats.customStats[slot] == (slot == settings.scoreSlot ? 2 :
                                             slot == settings.completionSlot ? 1 : before.customStats[slot]));
        }
        puts("[PASS] v44 fixture loads five commands, three distinct course banks and independent course stat updates");
        return 0;
    }
    if (strcmp(argv[2], "mixed") == 0)
    {
        const auto *training = config.instruction.trainingCourse(TrainingMode::None);
        assert(training != nullptr);
        const auto &course = training->settings;
        assert(course.mode == TrainingMode::OrderedMemory && course.rounds == 5);
        assert(training->frames.valid());
        assert(config.buttons.buttons[0].systemCommandId == RuntimeSystemCommandId::InstructionResponse);
        assert(config.buttons.buttons[1].systemCommandId == RuntimeSystemCommandId::InstructionResponseGame);
        assert(config.instruction.instructionSettings.roundCount == 10 && config.instruction.instructionEffectCount == 2);
        const auto effectSlot = config.instruction.instructionEffects[0].statSlot;
        PetStatSnapshot stats = {};
        for (uint8_t slot = 0; slot < kPetBehaviorSlotCount; ++slot)
            stats.customStats[slot] = config.behavior.stats[slot].initialValue;
        auto initial = stats;
        assert(applyPetBehaviorInstructionResults(config.behavior, config.instruction, 1, 2, TrainingMode::None, stats));
        assert(stats.customStats[effectSlot] == 5);
        assert(stats.customStats[course.scoreSlot] == initial.customStats[course.scoreSlot]);
        assert(stats.customStats[course.completionSlot] == initial.customStats[course.completionSlot]);
        assert(applyPetBehaviorInstructionResults(config.behavior, config.instruction, 7, 5, course.mode, stats));
        assert(stats.customStats[course.scoreSlot] == 3 && stats.customStats[course.completionSlot] == 1);
        assert(stats.customStats[effectSlot] == 5);
        puts("[PASS] Both exported game buttons and independent result effects load for the same species");
        return 0;
    }
#endif
    const bool maximum=strcmp(argv[2],"maximum")==0;
    const bool weighted=strcmp(argv[2],"weighted")==0, minimum=strcmp(argv[2],"minimum")==0;
    const InstructionResponseSettings expected = maximum ?
        InstructionResponseSettings{20,10000,10000,{65535,65535,65535}} : weighted ?
        InstructionResponseSettings{20,10000,10000,{0,65535,65535}} : minimum ?
        InstructionResponseSettings{1,500,100,{65535,0,0}} : InstructionResponseSettings{};
    const auto &settings=config.instruction.instructionSettings;
    const bool noGo=maximum || strcmp(argv[2],"nogo")==0;
    assert(settings.hard==(noGo || strcmp(argv[2],"hard")==0) && settings.noGoEnabled==noGo);
    assert(settings.typeWeights[0]==(maximum?65535:noGo?0:1) && settings.typeWeights[1]==(noGo?65535:0));
    assert(settings.roundCount==expected.roundCount && settings.answerMs==expected.answerMs &&
           settings.feedbackMs==expected.feedbackMs);
    for(uint8_t item=0;item<3;++item) assert(settings.targetWeights[item]==expected.targetWeights[item]);
    if (maximum) { assert(config.instruction.instructionEffectCount==24); }
    else if (strcmp(argv[2],"effects")==0) {
        assert(config.instruction.instructionEffectCount==2);
        const auto &correct=config.instruction.instructionEffects[0];
        const auto &wrong=config.instruction.instructionEffects[1];
        assert(correct.group==0 && wrong.group==1 && correct.statSlot==wrong.statSlot);
        assert(correct.value==5 && wrong.value==-5);
        PetStatSnapshot values={};
        for(uint8_t slot=0;slot<kPetBehaviorSlotCount;++slot) values.customStats[slot]=config.behavior.stats[slot].initialValue;
        assert(values.customStats[correct.statSlot]==9 && config.behavior.stats[correct.statSlot].maxValue==10);
        assert(applyPetBehaviorInstructionResults(config.behavior, config.instruction, 1, 2, TrainingMode::None, values));
        assert(values.customStats[correct.statSlot]==5);
    } else assert(config.instruction.instructionEffectCount==0);
    assert(config.buttons.buttons[0].systemCommandId==RuntimeSystemCommandId::InstructionResponse);
    for (uint8_t i=0;i<3;++i) {
        assert(config.instruction.instructionOptions[i].valid() && config.instruction.instructionOptions[i].shared());
        assert(config.playback.systemAnimations[35+i].valid());
        for (uint8_t j=0;j<i;++j) assert(config.instruction.instructionOptions[i].animationId!=config.instruction.instructionOptions[j].animationId);
    }
    assert(config.playback.systemAnimations[38].valid()==(weighted||noGo) && config.playback.systemAnimations[39].valid()==(weighted||noGo));
    for(uint8_t role=40;role<43;++role) assert(config.playback.systemAnimations[role].valid()==noGo);
    InstructionResponse game;
    game.start(settings,[](uint32_t bound)->uint32_t {return bound-1;});
    uint32_t now=0;
    for(uint8_t round=0;round<settings.roundCount;++round) {
        assert(game.phase()==InstructionResponse::Phase::Preparing);
        assert(game.targetItem()==(minimum?0:2));
        assert(game.isNoGo()==noGo);
        game.ready(now,0);
        for(uint8_t position=0;position<3;++position)
            if((!noGo || (maximum && round%2)) && game.itemAt(position)==game.targetItem()) game.input(1<<position,1<<position,now+settings.answerMs-1);
        game.update(now+settings.answerMs-1);assert(game.phase()==InstructionResponse::Phase::Answer);
        now+=settings.answerMs;game.update(now);assert(game.phase()==InstructionResponse::Phase::Feedback && game.correct()==!(maximum && round%2));
        now+=700;game.ready(now,0);
        game.update(now+settings.feedbackMs-1);assert(game.phase()==InstructionResponse::Phase::Feedback);
        now+=settings.feedbackMs;game.update(now);
    }
    assert(game.phase()==InstructionResponse::Phase::Finished && game.completedRounds()==settings.roundCount);
    uint32_t results=0; uint8_t count=0;
    assert(game.consumeCompletion(results,count) && count==settings.roundCount);
    assert(!game.consumeCompletion(results,count));
    if(maximum) {
        assert(results==0x55555);
        PetStatSnapshot values={};
        for(uint8_t slot=0;slot<kPetBehaviorSlotCount;++slot) values.customStats[slot]=config.behavior.stats[slot].initialValue;
        assert(applyPetBehaviorInstructionResults(config.behavior, config.instruction, results, count, TrainingMode::None, values));
        for(uint8_t slot=0;slot<kPetBehaviorSlotCount;++slot) {
            const uint32_t index=config.behavior.stats[slot].initialValue-9;
            assert(index<12 && values.customStats[slot]==UINT32_MAX-(index+5)-(index%2?index:0));
        }
        puts("[PASS] maximum 20 rounds/24 effects/12 distinct Stat identities: ordered changes, sets, per-step clamps and single consumption");
    }
    puts("[PASS] Web export settings, weights and roles drive the game through final feedback with distinct option references");
}
