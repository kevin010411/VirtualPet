#ifndef APPEARANCE_SELECTION_CONTROLLER_H
#define APPEARANCE_SELECTION_CONTROLLER_H

#include <Arduino.h>
#include "appearance/AppearanceLoader.h"

class Renderer;
class LayoutRenderer;

class AppearanceSelectionController
{
public:
    AppearanceSelectionController(Renderer &renderer, AppearanceLoader &appearanceLoader,
                                  LayoutRenderer &layout);

    bool start(uint8_t speciesSlot, uint8_t currentOutfitSlot, uint8_t unlockMask);
    bool startSpecies(const uint8_t (*choices)[2], uint8_t count);
    bool selectingStartupSpecies() const { return selectingOutfit && speciesOptions; }
    const OutfitPreview &startupChoice() const { return selectedOutfitPreview; }
    bool isActive() const;
    void move(bool forward);
    bool onConfirm(uint8_t &selectedOutfitSlot, bool &requiresUnlock);
    void exit();
    void requestFullRedraw();
    void render(unsigned long now);

private:
    static constexpr size_t maxOutfitOptions = 8;

    Renderer &renderer;
    AppearanceLoader &appearanceLoader;
    LayoutRenderer &layout;
    bool selectingOutfit = false;
    uint8_t speciesSlot = 1;
    uint8_t unlockMask = 0;
    uint8_t outfitOptions[maxOutfitOptions] = {};
    const uint8_t (*speciesOptions)[2] = nullptr;
    size_t outfitOptionCount = 0;
    size_t selectedOutfitIndex = 0;
    OutfitPreview selectedOutfitPreview = {};
    uint16_t outfitPreviewFrame = 1;
    unsigned long lastOutfitPreviewFrameTime = 0;

    void loadSelectedOutfitPreview();
    bool preparePreviewLayout();
};

#endif // APPEARANCE_SELECTION_CONTROLLER_H
