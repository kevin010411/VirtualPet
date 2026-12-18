#ifndef RENDERER_H
#define RENDERER_H

#include <Arduino.h>
#include "platform/Panel.h"
#include "resources/AssetRuntimeContract.h"
#include "common/AppProfile.h"
#if ENABLE_STARTUP_ERROR_DETAIL || ENABLE_ASSET_ERROR_DETAIL || ENABLE_SAVE_STATUS_DISPLAY
#include "display/TftDebugDisplay.h"
#endif

class AssetResources;
class SPIClass;
struct DisplayRect;

class Renderer
{
public:
    Renderer(Panel *ref_tft, AssetResources &resources, SPIClass *pixelSpi = nullptr);
    ~Renderer();

    void setAnimationArea(uint8_t x, uint8_t y, uint8_t width = 128, uint8_t height = 96);
    bool ShowDataFrame(const AssetData::AssetFrameAddress &address,
                       int xmin = -1,
                       int ymin = -1,
                       int batch_lines = 12, uint16_t expectedWidth = 0, uint16_t expectedHeight = 0,
                       const DisplayRect *crop = nullptr);
    bool ShowAnimationFrame(const AssetData::AnimationRef &animation,
                            uint8_t versionIndex,
                            uint16_t frameIndex,
                            int xmin = -1,
                            int ymin = -1,
                            int batchLines = 12, uint16_t expectedWidth = 0, uint16_t expectedHeight = 0);
    bool setAnimation(const AssetData::AnimationRef &animation,
                      uint8_t versionIndex,
                      bool playOnce, unsigned long *intervalMs = nullptr);
    bool currentLayoutId(uint8_t &layoutId, bool *fullScreen = nullptr) const;
    bool willRestartAnimationLoop() const;
    bool advanceAnimationFrame();
    bool animationFrameFailed() const;
#if defined(STM32F103xB)
    bool takeDisplayRedraw();
    void prefetchStream();
#endif
#if ENABLE_PROJECT_MENUS
    void clearMenuBelow(uint8_t y);
#endif
#if ENABLE_INSTRUCTION_RESPONSE
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
    void clearInstructionPromptTop();
#endif
    void clearInstructionOptions();
    void showInstructionFeedback(bool correct);
    void showTrainingResult(uint8_t score, uint8_t total, bool passed);
    void showTrainingRecall(uint16_t recentChoices, uint8_t count);
#endif
    // Immediate scene drawing borrows the decoder workspace and display.
    Panel &pixelDisplay();
    uint16_t *pixelWorkspace();
    bool writePixelBand(uint8_t top, uint8_t width, uint8_t rows);

    void showResourceError();
#if ENABLE_STAT_EVENTS
    void showRoundComplete();
#endif
    void showResourceError(const char *resource);
#if ENABLE_STARTUP_ERROR_DETAIL
    void showStartupResourceError(const char *fallbackResource,
                                  const char *debugStage);
#endif
#if ENABLE_SAVE_STATUS_DISPLAY
    DebugDisplay &debugDisplay();
#endif
#if ENABLE_STARTUP_ERROR_DETAIL || ENABLE_ASSET_ERROR_DETAIL || ENABLE_SAVE_STATUS_DISPLAY
    void renderDebugOverlay();
#endif
#if ENABLE_BOOT_WAKE_TIMING
    bool hasRenderedFrame() const;
#endif

private:
    struct AnimationState;
#if ENABLE_STARTUP_ERROR_DETAIL || ENABLE_ASSET_ERROR_DETAIL
    void showAssetDataDebug(const char *fallbackResource = nullptr,
                            const char *debugStage = nullptr);
#endif

    Panel *tft;
    AssetResources &resources;
    SPIClass *pixelSpi;
    AnimationState *state;
#if ENABLE_STARTUP_ERROR_DETAIL || ENABLE_ASSET_ERROR_DETAIL || ENABLE_SAVE_STATUS_DISPLAY
    TftDebugDisplay debug;
#endif
};

#endif
