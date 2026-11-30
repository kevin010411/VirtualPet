#pragma once
#include <stdint.h>

enum class AppearanceChangeResult : uint8_t
{
    Applied,
    ConfigurationFailed, // Fatal: required runtime configuration is unavailable.
    PetStateRejected,
    UnlockFailed,
    SaveFailed,
};
