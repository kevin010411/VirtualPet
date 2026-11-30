#include "controller/SystemCommandCatalog.h"

namespace
{
constexpr CompiledSystemCommand kCompiledSystemCommands[] = {
#if ENABLE_INSTRUCTION_RESPONSE
    {AppCommandId::InstructionResponse, RuntimeSystemCommandId::InstructionResponse},
#endif
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    {AppCommandId::InstructionResponseGame, RuntimeSystemCommandId::InstructionResponseGame},
#endif
#if ENABLE_TRAINING_COURSES
    {AppCommandId::TrainingTiming, RuntimeSystemCommandId::TrainingTiming},
    {AppCommandId::OrderedMemory, RuntimeSystemCommandId::OrderedMemory},
    {AppCommandId::TrainingMatching, RuntimeSystemCommandId::TrainingMatching},
#endif
#if ENABLE_COMMAND_PREDICT
    {AppCommandId::Predict, RuntimeSystemCommandId::Predict},
#endif
#if ENABLE_GUESS_GAME
    {AppCommandId::GuessGame, RuntimeSystemCommandId::GuessGame},
#endif
    {AppCommandId::Status, RuntimeSystemCommandId::Status},
    {AppCommandId::AdvanceDay, RuntimeSystemCommandId::AdvanceDay},
#if ENABLE_CAPTURE_GAME
    {AppCommandId::CaptureGame, RuntimeSystemCommandId::CaptureGame},
#endif
#if ENABLE_COLLECTION_CATALOG
    {AppCommandId::CollectionCatalog, RuntimeSystemCommandId::CollectionCatalog},
#endif
#if ENABLE_COMMAND_OUTFIT
    {AppCommandId::ChangeOutfit, RuntimeSystemCommandId::ChangeOutfit},
#endif
#if ENABLE_SHOP
    {AppCommandId::Shop, RuntimeSystemCommandId::Shop},
    {AppCommandId::Inventory, RuntimeSystemCommandId::Inventory},
#endif
};
} // namespace

const CompiledSystemCommand *findCompiledSystemCommand(RuntimeSystemCommandId id)
{
    for (const CompiledSystemCommand &command : kCompiledSystemCommands)
        if (command.runtimeId == id)
            return &command;
    return nullptr;
}
