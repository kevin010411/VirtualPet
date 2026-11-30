#ifndef SYSTEM_COMMAND_CATALOG_H
#define SYSTEM_COMMAND_CATALOG_H

#include <stdint.h>
#include "common/AppProfile.h"

enum class AppCommandId : uint8_t
{
    None = APP_COMMAND_NONE,
    InstructionResponse = APP_COMMAND_INSTRUCTION_RESPONSE,
    Predict = APP_COMMAND_PREDICT,
    GuessGame = APP_COMMAND_GUESS_GAME,
    ChangeOutfit = APP_COMMAND_CHANGE_OUTFIT,
    Status = APP_COMMAND_STATUS,
    ChangeSpecies = APP_COMMAND_CHANGE_SPECIES,
    UserAction = APP_COMMAND_USER_ACTION,
    CollectionCatalog = APP_COMMAND_COLLECTION_CATALOG,
    Shop = APP_COMMAND_SHOP,
    Inventory = APP_COMMAND_INVENTORY,
    AdvanceDay = 16,
    Menu = 17,
    CaptureGame = APP_COMMAND_CAPTURE_GAME,
    InstructionResponseGame = 19,
    TrainingTiming = 20,
    OrderedMemory = 21,
    TrainingMatching = 22,
};

enum class RuntimeSystemCommandId : uint16_t
{
    Predict = 0,
    GuessGame = 1,
    Status = 2,
    ChangeOutfit = 3,
    ChangeSpecies = 4,
    CollectionCatalog = 5,
    InstructionResponse = 6,
    Shop = 7,
    Inventory = 8,
    AdvanceDay = 9,
    CaptureGame = 10,
    InstructionResponseGame = 11,
    TrainingTiming = 12,
    OrderedMemory = 13,
    TrainingMatching = 14,
};

struct CompiledSystemCommand
{
    AppCommandId command;
    RuntimeSystemCommandId runtimeId;
};

// Returns null when the runtime ID has no compiled handler.
const CompiledSystemCommand *findCompiledSystemCommand(RuntimeSystemCommandId id);

#endif // SYSTEM_COMMAND_CATALOG_H
