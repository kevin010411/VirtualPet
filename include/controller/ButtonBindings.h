#pragma once

#include "controller/SystemCommandCatalog.h"

constexpr uint8_t kPetBehaviorButtonCount = 8;

enum class PetBehaviorButtonKind : uint8_t { Empty, UserAction, SystemCommand, Menu };

// DeviceScopes and IdleButtons both store eight (kind, target) pairs.
struct PetBehaviorButtonConfig {
    PetBehaviorButtonKind kind;
    uint8_t target;

    RuntimeSystemCommandId systemCommandId() const { return static_cast<RuntimeSystemCommandId>(target); }
};

struct ButtonBindings {
    PetBehaviorButtonConfig buttons[kPetBehaviorButtonCount];
};
static_assert(sizeof(ButtonBindings) == 16, "Runtime button wire layout");
