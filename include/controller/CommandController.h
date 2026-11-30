#ifndef COMMAND_CONTROLLER_H
#define COMMAND_CONTROLLER_H

#include <Arduino.h>
#include <stddef.h>
#include "common/AppProfile.h"
#include "animation/Animation.h"
#include "controller/ButtonBindings.h"
#include "display/ScreenLayoutConfig.h"

class CommandController
{
public:
    void configure(const ButtonBindings &bindings, const ScreenLayoutConfig &layout);
    void resetSelection();
    void move(bool forward);
    void next() { move(true); }
    void prev() { move(false); }
    uint8_t currentTargetSlot() const;

    AppCommandId currentCommandId() const;
    int commandCount() const;
    int selectedSlot() const;
    int previousSlot() const;
    bool isSlotVisible(int slot) const;

private:
    friend class CommandExecutor;
    struct CommandSlot
    {
        AppCommandId id;
        uint8_t targetSlot;
        bool visible;
    };

    int selected = 0;
    int previous = 0;
    CommandSlot slots[kPetBehaviorButtonCount] = {};

    static constexpr CommandSlot emptySlot();
    static CommandSlot systemCommandSlot(RuntimeSystemCommandId runtimeId);
    static CommandSlot buttonSlot(const PetBehaviorButtonConfig &button);
    const CommandSlot &slotAt(int slot) const;

};

#endif // COMMAND_CONTROLLER_H
