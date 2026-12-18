#ifndef FRAME_DECODER_H
#define FRAME_DECODER_H

#include <Arduino.h>
#include "platform/Panel.h"
#include "common/AppProfile.h"
#include <SdFat.h>
#include "resources/BundleReader.h"

class SPIClass;
struct DisplayRect;

namespace FrameDecoder
{
constexpr uint16_t kDefaultAnimWidth = 128;
constexpr uint16_t kDefaultAnimHeight = 96;
constexpr uint16_t kWorkingBatchLines = 12;
constexpr size_t kDataReadBufferBytes = AssetData::kDataReadBufferBytes;
constexpr size_t kLineBufferPixels = static_cast<size_t>(kDefaultAnimWidth) * kWorkingBatchLines;

constexpr bool kCenterStreams = !VP_INDEXED_ONLY_CENTER;
void showAssetDataError(Panel *tft, const char *resource);
#if defined(STM32F103xB)
// Two four-row DMA batches and two sectors share the existing 3 KiB buffer.
constexpr unsigned kStreamBatch = 512;
constexpr unsigned kAheadBytes = (kLineBufferPixels - 2 * kStreamBatch) * sizeof(uint16_t);
static_assert(kAheadBytes >= 512 && kAheadBytes % 512 == 0);
bool showStreamFrame(SdBaseFile &file, BundleReader &bundle, uint32_t directory,
                     uint16_t frameCount, const AssetData::AssetFrameAddress &address,
                     Panel &tft, SPIClass *spi, AssetData::FrameReadBuffer &buffer,
                     uint16_t *lines, unsigned top, bool fullScreen, uint32_t &resume,
                     uint16_t prefetched = 0, uint8_t height = 96);
#endif
bool showDataFrame(BundleReader &bundleReader,
                   const AssetData::AssetFrameAddress &address,
                   Panel *tft,
                   uint8_t *readBuffer,
                   size_t readBufferSize,
                   uint16_t *lineBuffer,
                   size_t lineBufferPixels,
                   int xmin,
                   int ymin,
                   int batchLines,
                   uint16_t expectedWidth = 0,
                   uint16_t expectedHeight = 0,
                   SPIClass *pixelSpi = nullptr, const DisplayRect *crop = nullptr,
                   AssetData::SectorTail *tail = nullptr, bool *transferFailed = nullptr);
} // namespace FrameDecoder

#endif
