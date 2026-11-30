#include "controller/CommandController.h"

constexpr CommandController::CommandSlot CommandController::emptySlot()
{
    return {AppCommandId::None, 0, false};
}

CommandController::CommandSlot CommandController::systemCommandSlot(RuntimeSystemCommandId runtimeId)
{
    const CompiledSystemCommand *command = findCompiledSystemCommand(runtimeId);
    if (command == nullptr) return emptySlot();
    return {command->command, 0, true};
}

CommandController::CommandSlot CommandController::buttonSlot(const PetBehaviorButtonConfig &button)
{
    if (!button.active || button.kind == PetBehaviorButtonKind::Empty)
        return emptySlot();
    if (button.kind == PetBehaviorButtonKind::UserAction)
        return {AppCommandId::UserAction, button.actionSlot, true};
    if (button.kind == PetBehaviorButtonKind::SystemCommand)
        return systemCommandSlot(button.systemCommandId);
#if ENABLE_PROJECT_MENUS
    if (button.kind == PetBehaviorButtonKind::Menu)
        return {AppCommandId::Menu, button.menuSlot, true};
#endif
    return emptySlot();
}

void CommandController::configure(const ButtonBindings &bindings, const ScreenLayoutConfig &layout)
{
    for (uint8_t slot = 0; slot < kPetBehaviorButtonCount; ++slot)
    {
        slots[slot] = buttonSlot(bindings.buttons[slot]);
        bool displayed = false;
        for (uint8_t index = 0; index < layout.screenBlockCount; ++index)
        {
            const ScreenBlockConfig &block = layout.screenBlocks[index];
            displayed |= block.kind == ScreenBlockKind::Button && block.source == slot + 1;
        }
        slots[slot].visible &= displayed;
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

uint8_t CommandController::currentTargetSlot() const
{
    return slotAt(selected).targetSlot;
}

AppCommandId CommandController::currentCommandId() const
{
    return slotAt(selected).id;
}

int CommandController::commandCount() const
{
    return kPetBehaviorButtonCount;
}

int CommandController::selectedSlot() const
{
    return selected;
}

int CommandController::previousSlot() const
{
    return previous;
}

bool CommandController::isSlotVisible(int slot) const
{
    return slot >= 0 && slot < commandCount() && slotAt(slot).visible;
}

const CommandController::CommandSlot &CommandController::slotAt(int slot) const
{
    if (slot < 0 || slot >= commandCount())
        return slots[0];

    return slots[slot];
}
