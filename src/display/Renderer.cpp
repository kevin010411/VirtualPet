#include "display/Renderer.h"
#include "DisplayRecovery.h"

#include <Arduino.h>
#include "platform/Panel.h"
#include <SdFat.h>
#include <string.h>
#if ENABLE_ASSET_ERROR_DETAIL
#include <stdio.h>
#endif
#include "common/LittleEndian.h"
#include "display/FrameDecoder.h"
#include "display/FrameTiming.h"
#include "resources/AssetResources.h"
#include "platform/TftDmaTransfer.h"

struct Renderer::AnimationState
{
    AssetData::AnimationRef animation = {};
    uint8_t versionIndex = 0;
    uint16_t nextFrame = 0;
    uint16_t maxFrame = 0;
    uint8_t layoutId = 0;
    bool fullScreen = false;
    DisplayRecovery recovery;
#if defined(STM32F103xB)
    SdBaseFile stream;
    uint32_t streamDirectory = 0;
    uint16_t streamFrame = 0;
    uint32_t streamResume = 0;
    uint16_t streamAhead = 0;
#endif
    bool playOnce = false;
    bool animationFrameFailed = false;
    uint8_t animationX = 0;
    uint8_t animationY = 32;
    uint8_t animationWidth = 128;
    uint8_t animationHeight = 96;
    alignas(uint64_t) uint16_t lineBuffer[FrameDecoder::kLineBufferPixels] = {};
#if ENABLE_BOOT_WAKE_TIMING
    bool hasRenderedFrame = false;
#endif
};

Renderer::Renderer(Panel *ref_tft, AssetResources &resourcesRef, SPIClass *pixelSpi)
    : tft(ref_tft), resources(resourcesRef), pixelSpi(pixelSpi), state(new AnimationState)
#if ENABLE_STARTUP_ERROR_DETAIL || ENABLE_ASSET_ERROR_DETAIL || ENABLE_SAVE_STATUS_DISPLAY
      , debug(ref_tft)
#endif
{
}

Renderer::~Renderer()
{
    delete state;
}

void Renderer::setAnimationArea(uint8_t x, uint8_t y, uint8_t width, uint8_t height)
{
#if defined(STM32F103xB)
    if (FrameDecoder::kCenterStreams && (state->animationX != x || state->animationY != y ||
        state->animationWidth != width || state->animationHeight != height))
        resources.frameReadBuffer().discardStreamBytes();
#endif
    state->animationX = x;
    state->animationY = y;
    state->animationWidth = width;
    state->animationHeight = height;
}

#if defined(STM32F103xB)
void Renderer::prefetchStream()
{
    auto &buffer = resources.frameReadBuffer();
    if (!FrameDecoder::kCenterStreams || !state->streamDirectory || state->fullScreen || buffer.holdStream || state->streamFrame != state->nextFrame ||
        state->nextFrame >= state->maxFrame || buffer.streamOwner != &state->stream ||
        state->streamAhead >= FrameDecoder::kAheadBytes) return;
    // Most small frames already meet their budget. Avoid speculative reads
    // for these frames, especially during rapid menu navigation.
    // A length split across sectors is unknown. Read it on demand instead
    // of charging two speculative sectors to a potentially small frame.
    if (buffer.end - buffer.begin < 2 || LittleEndian::readU16(buffer.bytes + buffer.begin) <= 8192)
        return;
    auto &file = state->stream;
    if (file.fileSize() - file.curPosition() < 512) return;
    // One sector per idle tick. Any other use of the workspace drops the
    // pending bytes. streamResume still points to the next frame length.
    auto *ahead = reinterpret_cast<uint8_t *>(state->lineBuffer + 2 * FrameDecoder::kStreamBatch);
#if TFT_FRAME_TIMING_ENABLED
    const uint32_t started = micros();
#endif
    if (file.read(ahead + state->streamAhead, 512) != 512)
    {
        buffer.discardStreamBytes();
        file.close();
        state->streamDirectory = 0;
        return;
    }
#if TFT_FRAME_TIMING_ENABLED
    if (!state->streamAhead) buffer.prefetchUs = 0;
    buffer.prefetchUs += micros() - started;
#endif
    state->streamAhead += 512;
}

bool Renderer::takeDisplayRedraw()
{
    if (!state->recovery.beginTick()) return false;
    // advanceAnimationFrame accepted the deferred draw. Replay its index once.
    if (state->nextFrame) --state->nextFrame;
    return true;
}
#endif

bool Renderer::ShowDataFrame(const AssetData::AssetFrameAddress &address,
                             int xmin,
                             int ymin,
                             int batch_lines, uint16_t expectedWidth, uint16_t expectedHeight,
                             const DisplayRect *crop)
{
    auto &buffer = resources.frameReadBuffer();
#if defined(STM32F103xB)
    // A button entirely above/below the animation only borrows the SD buffer.
    if (FrameDecoder::kCenterStreams && !state->fullScreen && !crop && ymin >= 0 && expectedHeight &&
        (ymin + expectedHeight <= state->animationY || ymin >= state->animationY + state->animationHeight))
        buffer.releaseStreamBytes();
    else
#endif
        buffer.discardStreamBytes();
    const bool ok = state->recovery.draw([&](bool &failed) {
        const bool drawn = FrameDecoder::showDataFrame(
            resources.frameReader(), address, tft, buffer.bytes, sizeof(buffer.bytes),
            state->lineBuffer, FrameDecoder::kLineBufferPixels,
            xmin < 0 ? state->animationX : xmin,
            ymin < 0 ? state->animationY : ymin, batch_lines, expectedWidth, expectedHeight,
            pixelSpi, crop, &buffer.tail, &failed);
        if (failed) buffer.tail.size = 0;
        return drawn;
    });
    if (!ok)
    {
        FrameDecoder::showAssetDataError(tft, resources.frameReader().firstErrorResource());
#if ENABLE_ASSET_ERROR_DETAIL
        showAssetDataDebug();
#endif
    }
#if ENABLE_BOOT_WAKE_TIMING
    state->hasRenderedFrame |= ok;
#endif
    return ok;
}

#if ENABLE_PROJECT_MENUS
void Renderer::clearMenuBelow(uint8_t y)
{
    if (FrameDecoder::kCenterStreams) resources.frameReadBuffer().discardStreamBytes();
    tft->fillRect(0, y, 128, 160 - y, ST77XX_BLACK);
}
#endif

bool Renderer::ShowAnimationFrame(const AssetData::AnimationRef &animation,
                                  uint8_t versionIndex,
                                  uint16_t frameIndex,
                                  int xmin,
                                  int ymin,
                                  int batchLines, uint16_t expectedWidth, uint16_t expectedHeight)
{
    if (!animation.valid() || frameIndex == 0)
    {
        FrameDecoder::showAssetDataError(tft, "asset reference");
#if ENABLE_ASSET_ERROR_DETAIL
        showAssetDataDebug("asset reference", "invalid asset ref");
#endif
        return false;
    }
    if (xmin < 0 && ymin < 0)
    {
        const bool current = versionIndex == state->versionIndex && animation == state->animation;
        const bool full = current && state->fullScreen;
        if (!full && !state->animationWidth) return true;
        xmin = full ? 0 : state->animationX;
        ymin = full ? 0 : state->animationY;
        expectedWidth = full ? 128 : state->animationWidth;
        expectedHeight = full ? 160 : state->animationHeight;
#if defined(STM32F103xB)
        if (state->recovery.redrawPending()) return true;
        const bool center = FrameDecoder::kCenterStreams && current && !xmin &&
                            expectedWidth == 128 && expectedHeight > 0;
        if ((full || center) && state->streamDirectory && pixelSpi && tft &&
            tft->width() >= 128 && tft->height() >= ymin + expectedHeight &&
            batchLines == FrameDecoder::kWorkingBatchLines &&
            (frameIndex == 1 || frameIndex == state->streamFrame + 1) && frameIndex <= state->maxFrame)
        {
            const auto address = animation.frameAddress(versionIndex, frameIndex - 1);
            const uint16_t prefetched = state->streamAhead;
            if (FrameDecoder::kCenterStreams) state->streamAhead = 0;
            if (FrameDecoder::showStreamFrame(state->stream, resources.frameReader(),
                    state->streamDirectory, state->maxFrame, address, *tft, pixelSpi,
                    resources.frameReadBuffer(), state->lineBuffer, ymin, full, state->streamResume, prefetched, expectedHeight))
            {
                state->streamFrame = frameIndex;
#if ENABLE_BOOT_WAKE_TIMING
                state->hasRenderedFrame = true;
#endif
                return true;
            }
            resources.frameReadBuffer().discardStreamBytes();
            state->stream.close();
            state->streamDirectory = 0;
        }
#endif
    }
    return ShowDataFrame(animation.frameAddress(versionIndex, frameIndex - 1),
                         xmin, ymin, batchLines, expectedWidth, expectedHeight);
}

bool Renderer::setAnimation(const AssetData::AnimationRef &animation,
                            uint8_t versionIndex,
                            bool playOnce, unsigned long *intervalMs)
{
    state->animationFrameFailed = false;
    state->animation = {};
    state->maxFrame = 0;
    state->fullScreen = false;
#if defined(STM32F103xB)
    if (FrameDecoder::kCenterStreams) resources.frameReadBuffer().discardStreamBytes();
    state->stream.close();
    state->streamDirectory = 0;
    state->streamFrame = 0;
    if (FrameDecoder::kCenterStreams) state->streamAhead = 0;
#endif
    AssetData::AnimationRecord record = {};
    if (!resources.resolveAnimation(animation, versionIndex, record))
        return false;
    if (intervalMs && record.frameMs) *intervalMs = record.frameMs;
    state->animation = animation;
    state->versionIndex = versionIndex;
    state->nextFrame = 0;
    state->maxFrame = record.frameCount;
    state->layoutId = record.layoutId;
    state->fullScreen = record.fullScreen;
#if defined(STM32F103xB)
    if (record.hasStream && (record.fullScreen || FrameDecoder::kCenterStreams))
        state->streamDirectory = record.frameDirectoryOffset;
#endif
    state->playOnce = playOnce;
    return record.frameCount > 0;
}

bool Renderer::currentLayoutId(uint8_t &layoutId, bool *fullScreen) const
{
    if (!state->animation.valid() || state->maxFrame == 0)
        return false;
    layoutId = state->layoutId;
    if (fullScreen)
        *fullScreen = state->fullScreen;
    return true;
}

bool Renderer::willRestartAnimationLoop() const
{
    return state->maxFrame > 0 && state->nextFrame >= state->maxFrame;
}

bool Renderer::advanceAnimationFrame()
{
    if (!state->animation.valid() || state->maxFrame == 0)
    {
        state->animationFrameFailed = true;
        return true;
    }
    if (state->nextFrame >= state->maxFrame)
    {
        if (state->playOnce)
            return true;
        state->nextFrame = 0;
    }
    const bool ok = ShowAnimationFrame(
        state->animation, state->versionIndex, static_cast<uint16_t>(state->nextFrame + 1));
    if (ok)
        ++state->nextFrame;
    state->animationFrameFailed = !ok;
    return !ok;
}

bool Renderer::animationFrameFailed() const
{
    return state->animationFrameFailed;
}

#if ENABLE_STAT_EVENTS
void Renderer::showRoundComplete()
{
    if (FrameDecoder::kCenterStreams) resources.frameReadBuffer().discardStreamBytes();
    tft->fillRect(0, 0, 128, 160, ST77XX_BLACK);
    tft->setTextSize(1);
    tft->setTextColor(0xffff, ST77XX_BLACK);
    tft->setCursor(22, 65);
    tft->print("Round complete");
    tft->setCursor(10, 85);
    tft->print("Confirm: new round");
}
#endif

void Renderer::showResourceError()
{
    showResourceError(resources.firstAssetDataErrorResource());
}

void Renderer::showResourceError(const char *resource)
{
    if (FrameDecoder::kCenterStreams) resources.frameReadBuffer().discardStreamBytes();
    FrameDecoder::showAssetDataError(tft, resource);
#if ENABLE_ASSET_ERROR_DETAIL
    showAssetDataDebug(resource);
#endif
}

#if ENABLE_STARTUP_ERROR_DETAIL
void Renderer::showStartupResourceError(const char *fallbackResource,
                                        const char *debugStage)
{
    const char *recordedResource = resources.firstAssetDataErrorResource();
    const char *resource = recordedResource != nullptr && recordedResource[0] != '\0'
                               ? recordedResource
                               : fallbackResource;
    FrameDecoder::showAssetDataError(tft, resource);
    showAssetDataDebug(resource, debugStage);
}
#endif

#if ENABLE_SAVE_STATUS_DISPLAY
DebugDisplay &Renderer::debugDisplay() { return debug; }
#endif

#if ENABLE_STARTUP_ERROR_DETAIL || ENABLE_ASSET_ERROR_DETAIL
void Renderer::showAssetDataDebug(const char *fallbackResource,
                                  const char *debugStage)
{
#if ENABLE_ASSET_ERROR_DETAIL
    if (resources.frameReader().firstError() != AssetData::BundleError::None)
    {
        const AssetData::AssetFrameAddress address = resources.frameReader().firstErrorAddress();
        char detail[21] = {};
        snprintf(detail, sizeof(detail), "s%u o%u a%u v%u f%u",
                 address.speciesSlot, address.outfitSlot, address.animationId,
                 address.versionIndex, address.frameIndex);
        debug.showMessage(resources.frameReader().firstErrorName(), detail);
        return;
    }
#endif
    debug.showMessage(debugStage != nullptr && debugStage[0] != '\0'
                          ? debugStage
                          : "asset data error",
                      fallbackResource != nullptr && fallbackResource[0] != '\0'
                          ? fallbackResource
                          : "no reader detail");
}
#endif

#if ENABLE_STARTUP_ERROR_DETAIL || ENABLE_ASSET_ERROR_DETAIL || ENABLE_SAVE_STATUS_DISPLAY
void Renderer::renderDebugOverlay()
{
    if (FrameDecoder::kCenterStreams) resources.frameReadBuffer().discardStreamBytes();
    debug.render();
}
#endif
#if ENABLE_BOOT_WAKE_TIMING
bool Renderer::hasRenderedFrame() const { return state->hasRenderedFrame; }
#endif

#if ENABLE_INSTRUCTION_RESPONSE
#if ENABLE_LEGACY_INSTRUCTION_RESPONSE
void Renderer::clearInstructionPromptTop()
{
    if (FrameDecoder::kCenterStreams) resources.frameReadBuffer().discardStreamBytes();
    tft->fillRect(0, 0, 128, 32, ST77XX_BLACK);
}
#endif
void Renderer::clearInstructionOptions()
{
    if (FrameDecoder::kCenterStreams) resources.frameReadBuffer().discardStreamBytes();
    tft->fillRect(0, 128, 128, 32, ST77XX_BLACK);
}
void Renderer::showInstructionFeedback(bool correct)
{
    if (FrameDecoder::kCenterStreams) resources.frameReadBuffer().discardStreamBytes();
    tft->fillRect(0, 32, 128, 96, ST77XX_BLACK);
    if (correct)
    {
        tft->drawLine(36, 80, 56, 100, ST77XX_GREEN);
        tft->drawLine(56, 100, 92, 56, ST77XX_GREEN);
    }
    else
    {
        tft->drawLine(40, 56, 88, 104, ST77XX_RED);
        tft->drawLine(88, 56, 40, 104, ST77XX_RED);
    }
}

#if ENABLE_TRAINING_COURSES
void Renderer::showTrainingRecall(uint16_t choices, uint8_t count)
{
    if (FrameDecoder::kCenterStreams) resources.frameReadBuffer().discardStreamBytes();
    constexpr uint16_t colors[] = {0xAAA8, 0xEF18, 0x53F3};
    uint8_t remaining = count > 5 ? 5 : count;
    while (remaining)
    {
        const uint8_t x = 21 + 19 * --remaining;
        tft->fillRect(x, 82, 1, 12, ST77XX_WHITE);
        tft->fillRect(x + 1, 82, 8, 6, colors[choices & 3]);
        choices >>= 2;
    }
}

void Renderer::showTrainingResult(uint8_t score, uint8_t total, bool passed)
{
    if (FrameDecoder::kCenterStreams) resources.frameReadBuffer().discardStreamBytes();
    tft->fillScreen(ST77XX_BLACK);
    showInstructionFeedback(passed);
    const char display[] = {
        char('0' + score / 10), char('0' + score % 10), '/',
        char('0' + total / 10), char('0' + total % 10), '\0',
    };
    tft->setCursor(total < 10 ? 46 : 34, 117);
    tft->setTextColor(ST77XX_WHITE);
    tft->setTextSize(2);
    if (total < 10)
    {
        const char singleDigit[] = {display[1], '/', display[4], '\0'};
        tft->print(singleDigit);
    }
    else
        tft->print(display);
}
#endif
#endif

Panel &Renderer::pixelDisplay()
{
    if (FrameDecoder::kCenterStreams) resources.frameReadBuffer().discardStreamBytes();
    return *tft;
}

uint16_t *Renderer::pixelWorkspace()
{
    resources.frameReadBuffer().discardStreamBytes();
    return state->lineBuffer;
}

bool Renderer::writePixelBand(uint8_t top, uint8_t width, uint8_t rows)
{
    uint16_t *pixels = pixelWorkspace();
    bool wireOrder = false;
    return state->recovery.draw([&](bool &failed) {
        tft->startWrite();
        tft->setAddrWindow(0, top, width, rows);
        bool sent = panelTransferOk(*tft);
#if defined(STM32F103xB)
        if (sent)
        {
            TftDmaTransfer dma(pixelSpi);
            if (dma.active())
            {
                sent = dma.send(pixels, width * rows, wireOrder);
                // C8 swaps the reusable workspace in place on the first send.
                wireOrder = true;
                sent = dma.finish() && sent;
            }
            else
                tft->writePixels(pixels, width * rows);
        }
#else
        (void)wireOrder;
        tft->writePixels(pixels, width * rows);
#endif
        tft->endWrite();
        failed = !sent || !panelTransferOk(*tft);
        return !failed;
    });
}
