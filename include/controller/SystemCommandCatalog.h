#ifndef SYSTEM_COMMAND_CATALOG_H
#define SYSTEM_COMMAND_CATALOG_H

#include <stdint.h>
#include "common/AppProfile.h"

enum class CommandResultKind : uint8_t
{
    None,
    UserAction,
    Playback,
    Outfit,
    Collection,
    Guess,
    Predict,
    Instruction,
    Shop,
    Inventory,
    AdvanceDay,
    Menu,
    CaptureGame,
    InstructionGame,
    Status,
};

struct CommandBinding
{
    CommandResultKind kind;
    uint8_t parameter;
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

// Returns the configured intent, or null for an unsupported runtime command.
const CommandBinding *findCompiledSystemCommand(RuntimeSystemCommandId id);

#endif // SYSTEM_COMMAND_CATALOG_H
