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
    CommandBinding selectedCommand() const { return slots[selected]; }
    int commandCount() const { return kPetBehaviorButtonCount; }
    int selectedSlot() const { return selected; }
    int previousSlot() const { return previous; }
    bool isSlotVisible(int slot) const;

private:
    int selected = 0;
    int previous = 0;
    CommandBinding slots[kPetBehaviorButtonCount] = {};
};

#endif // COMMAND_CONTROLLER_H
