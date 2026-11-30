#include "display/FrameDecoder.h"
#include <string.h>
#include <algorithm>

#include "display/DisplayRect.h"
#include "display/FrameTiming.h"
#include "platform/TftDmaTransfer.h"

namespace FrameDecoder
{
void showAssetDataError(Adafruit_ST7735 *tft, const char *resource)
{
    if (tft == nullptr)
        return;

    tft->fillRect(0, 32, kDefaultAnimWidth, kDefaultAnimHeight, ST77XX_BLACK);
    tft->setTextColor(ST77XX_RED, ST77XX_BLACK);
    tft->setCursor(4, 64);
    tft->print(resource == nullptr || resource[0] == '\0' ? "asset data" : resource);
    tft->setCursor(8, 80);
    tft->print("resource error");
}

namespace
{
constexpr uint16_t kEncodedReadBytes = 512;

struct EncodedStream
{
    SdBaseFile &file;
    uint8_t *buffer;
    uint32_t unread;
    uint16_t position = 0, length = 0;

    bool readByte(uint8_t &value)
    {
        if (position == length)
        {
            length = std::min<uint32_t>(unread, kEncodedReadBytes);
            if (!length || file.read(buffer, length) != length) return false;
            unread -= length;
            position = 0;
        }
        value = buffer[position++];
        return true;
    }

    bool readU16LE(uint16_t &value)
    {
        uint8_t low, high;
        if (!readByte(low) || !readByte(high)) return false;
        value = uint16_t(high) << 8 | low;
        return true;
    }

    bool exhausted() const { return !unread && position == length; }
};

class TftFrameWriteSession
{
public:
    TftFrameWriteSession(Adafruit_ST7735 *display,
                         bool enabled,
                         int x,
                         int y,
                         uint16_t width,
                         uint16_t height)
        : tft(enabled ? display : nullptr)
    {
        if (tft == nullptr)
            return;

        tft->startWrite();
        tft->setAddrWindow(x, y, width, height);
    }

    ~TftFrameWriteSession()
    {
        finish();
    }

    void finish()
    {
        if (tft != nullptr)
        {
            tft->endWrite();
            tft = nullptr;
        }
    }

private:
    Adafruit_ST7735 *tft;
};

bool rejectDataFrame(BundleReader &bundleReader,
                     const AssetData::AssetFrameAddress &address,
                     AssetData::OpenFrame &frame)
{
    frame.file.close();
    bundleReader.rejectDecodedFrame(address, frame.volumeIndex);
    return false;
}
} // namespace


bool showDataFrame(BundleReader &bundleReader,
                   const AssetData::AssetFrameAddress &address,
                   Adafruit_ST7735 *tft,
                   uint8_t *readBuffer,
                   size_t readBufferSize,
                   uint16_t *lineBuffer,
                   size_t lineBufferPixels,
                   int xmin,
                   int ymin,
                   int batchLines, uint16_t expectedWidth, uint16_t expectedHeight, SPIClass *pixelSpi,
                   const DisplayRect *crop)
{
#if TFT_FRAME_TIMING_ENABLED
    const uint32_t frameStarted = micros();
#endif
    if (tft == nullptr || readBuffer == nullptr ||
        readBufferSize < kDataReadBufferBytes || lineBuffer == nullptr)
    {
        bundleReader.rejectDecodedFrame(address);
        return false;
    }

    AssetData::OpenFrame frame;
    if (!bundleReader.openFrame(address, frame))
        return false;

    const AssetData::FrameDescriptor &descriptor = frame.descriptor;
    if ((expectedWidth && descriptor.width != expectedWidth) ||
        (expectedHeight && descriptor.height != expectedHeight))
        return rejectDataFrame(bundleReader, address, frame);
    const uint32_t pixelCount = static_cast<uint32_t>(descriptor.width) * descriptor.height;
    const int safeBatchLines = batchLines < 1 ? 1 : batchLines;
    const size_t lineCapacity = static_cast<size_t>(descriptor.width) * safeBatchLines;
    if (lineCapacity > lineBufferPixels)
        return rejectDataFrame(bundleReader, address, frame);

    uint16_t *palette = reinterpret_cast<uint16_t *>(readBuffer + kEncodedReadBytes);
    EncodedStream reader{frame.file, readBuffer, descriptor.encodedSize};
    uint16_t paletteCount = 0;
    if (descriptor.codec == AssetData::kCodecPal8RunLiteral)
    {
        uint8_t paletteCountMinusOne = 0;
        if (!reader.readByte(paletteCountMinusOne))
            return rejectDataFrame(bundleReader, address, frame);
        paletteCount = static_cast<uint16_t>(paletteCountMinusOne) + 1;
        for (uint16_t index = 0; index < paletteCount; ++index)
        {
            if (!reader.readU16LE(palette[index]))
                return rejectDataFrame(bundleReader, address, frame);
        }
    }

    const auto readPixel = [&](uint16_t &pixel) {
        if (descriptor.codec != AssetData::kCodecPal8RunLiteral)
            return reader.readU16LE(pixel);
        uint8_t paletteIndex = 0;
        if (!reader.readByte(paletteIndex) || paletteIndex >= paletteCount)
            return false;
        pixel = palette[paletteIndex];
        return true;
    };

    const uint16_t outputWidth = crop ? crop->w : descriptor.width;
    const uint16_t outputHeight = crop ? crop->h : descriptor.height;
    if (crop)
    {
        xmin += crop->x;
        ymin += crop->y;
    }
    const bool frameFullyVisible = xmin >= 0 && ymin >= 0 &&
                                   xmin + outputWidth <= tft->width() && ymin + outputHeight <= tft->height();
    TftFrameWriteSession writeSession(tft, frameFullyVisible, xmin, ymin, outputWidth, outputHeight);
    int rowsPerBatch = safeBatchLines;
    uint16_t *batchBuffer = lineBuffer;
#if defined(STM32F103xB)
    const size_t dmaRows = lineBufferPixels / (2 * descriptor.width);
    TftDmaTransfer dma(frameFullyVisible && dmaRows != 0 ? pixelSpi : nullptr);
    if (frameFullyVisible)
    {
        if (!dma.active())
        {
            frame.file.close();
            return false;
        }
        if (dmaRows < static_cast<size_t>(rowsPerBatch))
            rowsPerBatch = static_cast<int>(dmaRows);
    }
    const size_t dmaBufferPixels = static_cast<size_t>(rowsPerBatch) * descriptor.width;
#endif

    uint16_t packetRemaining = 0;
    bool packetIsRun = false;
    uint16_t runPixel = 0;
    uint32_t producedPixels = 0;
    const int endRow = crop ? crop->bottom() : descriptor.height;
    for (uint16_t batchStartRow = 0; batchStartRow < endRow;
         batchStartRow = static_cast<uint16_t>(batchStartRow + rowsPerBatch))
    {
        int actualLines = batchStartRow + rowsPerBatch > endRow
                                    ? endRow - batchStartRow
                                    : rowsPerBatch;
        uint16_t *out = batchBuffer;
        const uint16_t *end = out + actualLines * descriptor.width;
        while (out != end)
        {
            if (!packetRemaining)
            {
                uint8_t control;
                if (!reader.readByte(control)) return rejectDataFrame(bundleReader, address, frame);
                packetRemaining = (control & 0x7fU) + 1U;
                packetIsRun = (control & 0x80U) != 0;
                if (packetRemaining > pixelCount - producedPixels || (packetIsRun && !readPixel(runPixel)))
                    return rejectDataFrame(bundleReader, address, frame);
            }
            const uint16_t count = std::min<uint16_t>(packetRemaining, end - out);
            if (packetIsRun) std::fill_n(out, count, runPixel);
            else
            {
                for (uint16_t i = 0; i < count; ++i)
                    if (!readPixel(out[i])) return rejectDataFrame(bundleReader, address, frame);
            }
            out += count;
            packetRemaining -= count;
            producedPixels += count;
        }

        int outputRow = batchStartRow;
        if (crop)
        {
            const int skip = crop->y > batchStartRow ? crop->y - batchStartRow : 0;
            if (skip >= actualLines) continue;
            actualLines -= skip;
            outputRow += skip - crop->y;
            for (int row = 0; row < actualLines; ++row)
                memmove(batchBuffer + row * outputWidth,
                        batchBuffer + (row + skip) * descriptor.width + crop->x,
                        outputWidth * sizeof(uint16_t));
        }
        if (!frameFullyVisible)
        {
            tft->drawRGBBitmap(xmin, ymin + outputRow, batchBuffer, outputWidth, actualLines);
            continue;
        }
        const size_t pixels = static_cast<size_t>(outputWidth) * actualLines;
#if defined(STM32F103xB)
        // send() waits for the preceding batch before giving its buffer back.
        if (!dma.send(batchBuffer, pixels))
        {
            frame.file.close();
            return false;
        }
        batchBuffer = batchBuffer == lineBuffer ? lineBuffer + dmaBufferPixels : lineBuffer;
#else
        tft->writePixels(batchBuffer, pixels);
#endif
    }

    const bool complete = endRow < descriptor.height ||
                          (producedPixels == pixelCount && packetRemaining == 0 && reader.exhausted());
    frame.file.close();
#if defined(STM32F103xB)
    if (!dma.finish())
        return false;
#endif
    writeSession.finish();
#if TFT_FRAME_TIMING_ENABLED
    if (complete && frameFullyVisible)
        recordFrameTiming(address, descriptor, dma.transferUs(), micros() - frameStarted);
#endif
    if (!complete)
        bundleReader.rejectDecodedFrame(address, frame.volumeIndex);
    return complete;
}
} // namespace FrameDecoder
