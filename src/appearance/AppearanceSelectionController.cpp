#include <algorithm>
#include "appearance/AppearanceSelectionController.h"

#include "display/Renderer.h"
#include "display/LayoutRenderer.h"

AppearanceSelectionController::AppearanceSelectionController(Renderer &rendererRef,
    AppearanceLoader &appearanceLoaderRef, LayoutRenderer &layoutRef)
    : renderer(rendererRef), appearanceLoader(appearanceLoaderRef), layout(layoutRef)
{
}

bool AppearanceSelectionController::start(uint8_t sourceSpeciesSlot, uint8_t currentOutfitSlot,
                                          uint8_t sourceUnlockMask)
{
    speciesOptions = nullptr;
    speciesSlot = sourceSpeciesSlot;
    unlockMask = sourceUnlockMask;
    outfitOptionCount = 0;
    selectedOutfitPreview = {};
    if (!appearanceLoader.loadOutfits(speciesSlot, unlockMask, outfitOptions, maxOutfitOptions, outfitOptionCount) ||
        !outfitOptionCount) return false;
    const auto end = outfitOptions + outfitOptionCount;
    const auto selected = std::find(outfitOptions, end, currentOutfitSlot);
    selectedOutfitIndex = selected == end ? 0 : selected - outfitOptions;

    selectingOutfit = true;
    loadSelectedOutfitPreview();
    return true;
}

bool AppearanceSelectionController::startSpecies(const uint8_t (*choices)[2], uint8_t count)
{
    speciesOptions = choices;
    outfitOptionCount = count;
    selectedOutfitIndex = 0;
    selectingOutfit = true;
    loadSelectedOutfitPreview();
    return selectedOutfitPreview.animation.valid();
}

bool AppearanceSelectionController::isActive() const
{
    return selectingOutfit;
}

bool AppearanceSelectionController::onConfirm(uint8_t &selectedOutfitSlot, bool &requiresUnlock)
{
    requiresUnlock = false;
    if (!outfitOptionCount)
    {
        exit();
        return false;
    }

    selectedOutfitSlot = outfitOptions[selectedOutfitIndex];
    requiresUnlock = (unlockMask & (1U << (selectedOutfitSlot - 1U))) == 0;
    if (requiresUnlock)
        return true;
    exit();
    return true;
}

void AppearanceSelectionController::exit()
{
    selectingOutfit = false;
    speciesOptions = nullptr;
    outfitOptionCount = 0;
    selectedOutfitPreview = {};
}

void AppearanceSelectionController::requestFullRedraw()
{
    layout.begin();
    lastOutfitPreviewFrameTime = 0;
}

bool AppearanceSelectionController::preparePreviewLayout()
{
    uint8_t layoutId = 0;
    return renderer.setAnimation(selectedOutfitPreview.animation, 0, false) &&
           renderer.currentLayoutId(layoutId) && layout.updatePlayback(layoutId);
}

void AppearanceSelectionController::render(unsigned long now)
{
    if (!selectedOutfitPreview.frameCount) return;
    if (!lastOutfitPreviewFrameTime)
    {
        if (!preparePreviewLayout()) return;
    }
    else if (now - lastOutfitPreviewFrameTime < selectedOutfitPreview.frameIntervalMs)
        return;

    lastOutfitPreviewFrameTime = now;
    renderer.ShowAnimationFrame(selectedOutfitPreview.animation, 0, outfitPreviewFrame);

    ++outfitPreviewFrame;
    if (outfitPreviewFrame > selectedOutfitPreview.frameCount)
        outfitPreviewFrame = 1;
}

void AppearanceSelectionController::loadSelectedOutfitPreview()
{
    outfitPreviewFrame = 1;
    lastOutfitPreviewFrameTime = 0;
    const uint8_t species = speciesOptions ? speciesOptions[selectedOutfitIndex][0] : speciesSlot;
    const uint8_t slot = speciesOptions ? speciesOptions[selectedOutfitIndex][1] : outfitOptions[selectedOutfitIndex];
    const bool locked = !speciesOptions && !(unlockMask & (1U << (slot - 1)));
    if (!appearanceLoader.findOutfitPreview(species, slot, locked, selectedOutfitPreview))
        selectedOutfitPreview = {};
}

void AppearanceSelectionController::move(bool forward)
{
    if (!isActive() || outfitOptionCount == 0)
        return;

    if (!forward)
        selectedOutfitIndex = (selectedOutfitIndex == 0) ? (outfitOptionCount - 1) : (selectedOutfitIndex - 1);
    else
        selectedOutfitIndex = (selectedOutfitIndex + 1) % outfitOptionCount;

    loadSelectedOutfitPreview();
}
