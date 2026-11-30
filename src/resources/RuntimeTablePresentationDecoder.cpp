#include "resources/detail/RuntimeTableDecoders.h"

namespace RuntimeTableInternal
{
namespace
{
bool compiledFeaturesAccept(const RuntimeTable &table)
{
    const uint32_t flags = table.featureFlags;
    constexpr uint32_t unsupported =
        (ENABLE_SHOP ? 0UL : kShopFeature) |
        (ENABLE_INSTRUCTION_RESPONSE ? 0UL : kInstructionResponseFeature) |
        (ENABLE_TRAINING_COURSES ? 0UL : kTrainingCoursesFeature) |
        (ENABLE_SEQUENCE_AUDIO ? 0UL : kSequenceAudioFeature) |
        (ENABLE_GUESS_GAME ? 0UL : kGuessGameFeature) |
        (ENABLE_COMMAND_PREDICT ? 0UL : kPredictFeature) |
        (ENABLE_STARTUP_ANIMATION ? 0UL : kStartupAnimationFeature) |
        (ENABLE_FIRST_START_ANIMATION ? 0UL : kFirstStartAnimationFeature) |
        (ENABLE_OUTFIT_CHOOSE_ANIMATION ? 0UL : kOutfitChooseAnimationFeature);
    if ((flags & unsupported) != 0 ||
        (!ENABLE_LEGACY_INSTRUCTION_RESPONSE && table.find(InstructionResponseConfig) != nullptr))
        return false;
    return (flags & kFirstStartAnimationFeature) == 0 ||
           (flags & kStartupAnimationFeature) != 0;
}

struct ScopeRecord
{
    uint8_t species, outfit;
    uint16_t firstRole, roleCount, configBytes;
    uint32_t configOffset;
};
struct ScopeHeader
{
    uint8_t states, sets, courses, instruction, flags, audioCount;
    uint16_t deathMask;
    AssetData::AnimationRef idle, death;
    uint8_t buttons[kPetBehaviorButtonCount][2];
};
static_assert(sizeof(ScopeRecord) == 12 && offsetof(ScopeRecord, configOffset) == 8);
static_assert(sizeof(ScopeHeader) == 32 && offsetof(ScopeHeader, deathMask) == 6 && offsetof(ScopeHeader, buttons) == 16);
static_assert(sizeof(RuntimePetStateConfig) == 32 && offsetof(RuntimePetStateConfig, idleAnimation) == 24);
static_assert(sizeof(StatusSetConfig) == 88 && offsetof(StatusSetConfig, conditions) == 8 &&
              offsetof(StatusSetConfig, versionCount) == 82 && sizeof(StatusSetCondition) == 24);
#if ENABLE_TRAINING_COURSES
static_assert(sizeof(TrainingRuntimeCourse) == 68 && offsetof(TrainingRuntimeCourse, frames) == 64);
#endif
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
static_assert(sizeof(InstructionResponseSettings) == 18 && offsetof(InstructionResponseSettings, typeWeights) == 14);
#endif
static_assert(sizeof(ScreenBlockConfig) == 16 && offsetof(ScreenBlockConfig, firstRule) == 6 &&
              offsetof(ScreenBlockConfig, ruleCount) == 8 && offsetof(ScreenBlockConfig, fallbackFrame) == 10 &&
              offsetof(ScreenBlockConfig, numericSettings) == 12, "Screen block wire layout");

struct ScopeReader
{
    const Source &source;
    uint32_t cursor, remaining;

    bool take(void *out, size_t bytes)
    {
        if (bytes > remaining || (bytes && !source.readAt(source.context, cursor, static_cast<uint8_t *>(out), bytes)))
            return false;
        cursor += bytes;
        remaining -= bytes;
        return true;
    }
    template<typename T, size_t N>
    bool rows(T (&out)[N], uint16_t count) { return count <= N && take(out, size_t(count) * sizeof(T)); }
};

bool loadScope(const RuntimeTable &table, uint8_t species, uint8_t outfit, RuntimeContract &contract)
{
    const Section *scopes = table.find(DeviceScopes), *roles = table.find(DeviceRoles), *data = table.find(DeviceConfig);
    ScopeRecord selected;
    if (!scopes || !roles || !data || !readRecord(table.source, *scopes, 0, reinterpret_cast<uint8_t *>(&selected)))
        return false;
    if (selected.species || selected.outfit) return false;
    for (uint16_t index = 1; index < scopes->count; ++index)
    {
        ScopeRecord entry;
        if (!readRecord(table.source, *scopes, index, reinterpret_cast<uint8_t *>(&entry))) return false;
        if (entry.species == species && (entry.outfit == 0 || entry.outfit == outfit))
        {
            selected = entry;
            if (entry.outfit == outfit) break;
        }
    }
    if (selected.roleCount > kFirmwarePlaybackRoleCount || uint32_t(selected.firstRole) + selected.roleCount > roles->count ||
        uint64_t(selected.configOffset) + selected.configBytes > uint32_t(data->count) * data->recordSize) return false;
    if (selected.roleCount && !table.source.readAt(table.source.context, roles->offset + uint32_t(selected.firstRole) * roles->recordSize,
                             reinterpret_cast<uint8_t *>(contract.playback.systemAnimations), selected.roleCount * roles->recordSize))
        return false;

    ScopeReader reader{table.source, data->offset + selected.configOffset, selected.configBytes};
    ScopeHeader header;
    auto &behavior = contract.behavior;
    if (!reader.take(&header, sizeof(header)) || !reader.rows(behavior.petStates, header.states) ||
        !reader.rows(contract.statusSets.sets, header.sets) ||
        ((table.featureFlags & kStatusFeature) != 0) != (header.sets != 0)) return false;
    if (!header.idle.valid()) return false;
    behavior.petStateCount = header.states;
    behavior.idleAnimation = header.idle;
    contract.statusSets.count = header.sets;
#if ENABLE_DEATH
    behavior.deathEnabled = header.flags & 1;
    behavior.deathStatMask = header.deathMask;
    behavior.deathAnimation = header.death;
#else
    if (header.flags & 1) return false;
#endif
#if ENABLE_TRAINING_COURSES
    if (!reader.rows(contract.instruction.trainingCourses, header.courses)) return false;
#else
    if (header.courses) return false;
#endif
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    if (header.instruction &&
        (!reader.take(&contract.instruction.instructionSettings, sizeof(InstructionResponseSettings)) ||
         !reader.rows(contract.instruction.instructionOptions, 3))) return false;
#else
    if (header.instruction) return false;
#endif
#if ENABLE_SEQUENCE_AUDIO
    static_assert(sizeof(SequenceAudioRef) == 8 && offsetof(SequenceAudioRef, sampleCount) == 4);
    if (!reader.rows(contract.playback.animationAudio, header.audioCount)) return false;
#else
    if (header.audioCount) return false;
#endif
#if ENABLE_CAPTURE_GAME
    contract.captureArtworkSpeciesSlot = header.flags & 2 ? species : 0;
#endif
    if (reader.remaining || header.instruction > 1 || (header.flags & ~3)) return false;
    for (uint8_t i = 0; i < header.sets; ++i)
        if (contract.statusSets.sets[i].conditionCount > kMaxStatusConditions) return false;
    contract.buttons.buttonCount = kPetBehaviorButtonCount;
    for (unsigned i = 0; i < kPetBehaviorButtonCount; ++i)
    {
        auto &button = contract.buttons.buttons[i];
        button.active = true;
        button.kind = static_cast<PetBehaviorButtonKind>(header.buttons[i][0]);
        const uint8_t target = header.buttons[i][1];
        if (button.kind == PetBehaviorButtonKind::UserAction)
        {
            if (target >= behavior.actionCount) return false;
            button.actionSlot = target;
        }
        else if (button.kind == PetBehaviorButtonKind::SystemCommand)
        {
            button.systemCommandId = static_cast<RuntimeSystemCommandId>(target);
            if (!findCompiledSystemCommand(button.systemCommandId)) return false;
        }
        else if (button.kind == PetBehaviorButtonKind::Menu)
        {
#if ENABLE_PROJECT_MENUS
            button.menuSlot = target;
#else
            return false;
#endif
        }
    }
    return true;
}
} // namespace

bool decodeRuntimePresentation(const RuntimeTable &table,
                               uint8_t speciesSlot,
                               uint8_t outfitSlot,
                               RuntimeContract &config)
{
    if (speciesSlot == 0 || outfitSlot == 0)
        return false;
#if ENABLE_SHOP
    config.shopEnabled = (table.featureFlags & kShopFeature) != 0;
#endif
    auto &layout = config.layout;
    const Section *rules = table.find(ScreenRules);
    if (!compiledFeaturesAccept(table) || !table.find(DeviceScreenBlocks) || !rules || rules->count > kMaxScreenRules ||
        !readBank(table, DeviceScreenBlocks, layout.screenBlocks, layout.screenBlockCount)) return false;
    layout.screenRuleCount = rules->count;
    for (uint16_t i = 0; i < rules->count; ++i)
    {
        uint8_t row[20];
        if (!readRecord(table.source, *rules, i, row)) return false;
        layout.screenRules[i] = {readU32(row), readU32(row + 8), readU16(row + 16)};
    }
    for (uint8_t i = 0; i < layout.screenBlockCount; ++i)
    {
        const auto &block = layout.screenBlocks[i];
        if (block.ruleCount > kMaxScreenRulesPerBlock ||
            uint32_t(block.firstRule) + block.ruleCount > layout.screenRuleCount) return false;
    }
    if (!loadScope(table, speciesSlot, outfitSlot, config)) return false;
    layout.layoutUnselected = config.playback.systemAnimations[static_cast<uint8_t>(FirmwarePlaybackRole::Layout)];
    layout.layoutSelected = config.playback.systemAnimations[static_cast<uint8_t>(FirmwarePlaybackRole::LayoutSel)];
    return config.layout.layoutUnselected.valid() && config.layout.layoutUnselected.shared() &&
           config.layout.layoutSelected.valid() && config.layout.layoutSelected.shared();
}
} // namespace RuntimeTableInternal
