#ifndef LAYOUT_RENDERER_H
#define LAYOUT_RENDERER_H

#include <Arduino.h>
#include "animation/Animation.h"

class CommandController;
class Renderer;
struct PersistedPetState;
class AssetResources;
struct PetBehaviorConfig;
struct PetBehaviorStatConfig;
struct ScreenLayoutConfig;
struct PetStatSnapshot;

class LayoutRenderer
{
public:
    LayoutRenderer(Renderer &renderer, AssetResources &resources, CommandController &commands);

    void configureRuntimeContract(const ScreenLayoutConfig &layout, const PetBehaviorConfig &behavior,
                                  const AssetData::BundleId &bundleId);
    void begin();
    void setCommandsVisible(bool visible) { commandsVisible = visible; }
    bool drawAll(void (*backgroundReady)() = nullptr);
    void drawSelection();
    void updateValues(const PetStatSnapshot &snapshot);
    void updateValues(const PersistedPetState &state);
    bool syncPlayback(const PetStatSnapshot &snapshot, void (*backgroundReady)() = nullptr);
    bool updatePlayback(uint8_t layoutId, void (*backgroundReady)() = nullptr);

private:
    Renderer &renderer;
    AssetResources &resources;
    CommandController &commands;
    const ScreenLayoutConfig *layout = nullptr;
    const PetBehaviorStatConfig *stats = nullptr;
    uint16_t activeStatMask = 0;
    uint32_t numericBlockMask = 0;
    AssetData::BundleId layoutBundleId = {};
    uint8_t activeLayoutId = 0;
    bool hasActiveLayout = false;
    bool commandsVisible = true;
    uint16_t numericFrames[32] = {};

    void restoreAnimationArea();
    void updateValues(const uint32_t *customStats, uint32_t stageDays);
    bool drawNumeric(uint8_t index);
    bool drawSlot(int slot, bool selected);
};

#endif // LAYOUT_RENDERER_H
