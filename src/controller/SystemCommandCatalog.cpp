#include "controller/SystemCommandCatalog.h"
#if ENABLE_TRAINING_COURSES
#include "game/TrainingCourse.h"
#endif

namespace
{
struct CompiledSystemCommand
{
    RuntimeSystemCommandId runtimeId;
    CommandBinding binding;
};

constexpr CompiledSystemCommand kCompiledSystemCommands[] = {
#if ENABLE_INSTRUCTION_RESPONSE
    {RuntimeSystemCommandId::InstructionResponse, {CommandResultKind::Instruction, 0}},
#endif
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    {RuntimeSystemCommandId::InstructionResponseGame, {CommandResultKind::InstructionGame, 0}},
#endif
#if ENABLE_TRAINING_COURSES
    {RuntimeSystemCommandId::TrainingTiming, {CommandResultKind::Instruction, static_cast<uint8_t>(TrainingMode::Timing)}},
    {RuntimeSystemCommandId::OrderedMemory, {CommandResultKind::Instruction, static_cast<uint8_t>(TrainingMode::OrderedMemory)}},
    {RuntimeSystemCommandId::TrainingMatching, {CommandResultKind::Instruction, static_cast<uint8_t>(TrainingMode::Matching)}},
#endif
#if ENABLE_COMMAND_PREDICT
    {RuntimeSystemCommandId::Predict, {CommandResultKind::Predict, 0}},
#endif
#if ENABLE_GUESS_GAME
    {RuntimeSystemCommandId::GuessGame, {CommandResultKind::Guess, 0}},
#endif
    {RuntimeSystemCommandId::Status, {CommandResultKind::Status, 0}},
    {RuntimeSystemCommandId::AdvanceDay, {CommandResultKind::AdvanceDay, 0}},
#if ENABLE_CAPTURE_GAME
    {RuntimeSystemCommandId::CaptureGame, {CommandResultKind::CaptureGame, 0}},
#endif
#if ENABLE_COLLECTION_CATALOG
    {RuntimeSystemCommandId::CollectionCatalog, {CommandResultKind::Collection, 0}},
#endif
#if ENABLE_COMMAND_OUTFIT
    {RuntimeSystemCommandId::ChangeOutfit, {CommandResultKind::Outfit, 0}},
#endif
#if ENABLE_SHOP
    {RuntimeSystemCommandId::Shop, {CommandResultKind::Shop, 0}},
    {RuntimeSystemCommandId::Inventory, {CommandResultKind::Inventory, 0}},
#endif
};
} // namespace

const CommandBinding *findCompiledSystemCommand(RuntimeSystemCommandId id)
{
    for (const CompiledSystemCommand &command : kCompiledSystemCommands)
        if (command.runtimeId == id)
            return &command.binding;
    return nullptr;
}
