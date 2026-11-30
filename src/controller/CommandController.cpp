#include "controller/CommandController.h"

namespace
{
CommandBinding buttonBinding(const PetBehaviorButtonConfig &button)
{
    if (!button.active) return {};
    switch (button.kind)
    {
    case PetBehaviorButtonKind::SystemCommand:
        if (const auto *binding = findCompiledSystemCommand(button.systemCommandId))
            return *binding;
        return {};
    case PetBehaviorButtonKind::UserAction:
        return {CommandResultKind::UserAction, button.actionSlot};
#if ENABLE_PROJECT_MENUS
    case PetBehaviorButtonKind::Menu:
        return {CommandResultKind::Menu, button.menuSlot};
#endif
    default:
        return {};
    }
}
} // namespace

void CommandController::configure(const ButtonBindings &bindings, const ScreenLayoutConfig &layout)
{
    for (auto &slot : slots) slot = {};
    for (uint8_t index = 0; index < layout.screenBlockCount; ++index)
    {
        const ScreenBlockConfig &block = layout.screenBlocks[index];
        if (block.kind != ScreenBlockKind::Button || block.source == 0 || block.source > kPetBehaviorButtonCount)
            continue;
        const uint8_t slot = block.source - 1;
        slots[slot] = buttonBinding(bindings.buttons[slot]);
    }
}

void CommandController::resetSelection()
{
    selected = 0;
    previous = selected;
    if (!isSlotVisible(selected))
        next();
}

void CommandController::move(bool forward)
{
    previous = selected;
    for (int step = 0; step < commandCount(); ++step)
    {
        selected = (selected + (forward ? 1 : commandCount() - 1)) % commandCount();
        if (isSlotVisible(selected))
            break;
    }
}

bool CommandController::isSlotVisible(int slot) const
{
    return slot >= 0 && slot < commandCount() && slots[slot].kind != CommandResultKind::None;
}
