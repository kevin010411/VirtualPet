#include "display/FrameDecoder.h"
#include <string.h>
#include <algorithm>

#include "display/DisplayRect.h"
#include "display/FrameTiming.h"
#include "TftFrameWriteSession.h"
#include "platform/TftDmaTransfer.h"

namespace FrameDecoder
{
void showAssetDataError(Panel *tft, const char *resource)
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
constexpr uint16_t kSdSectorBytes = 512;

#if defined(STM32F103xB) && defined(ENABLE_DEDICATED_SPI) && ENABLE_DEDICATED_SPI
class SdFrameReadSession
{
public:
    explicit SdFrameReadSession(SdFat *sd)
    {
        if (sd && sd->hasDedicatedSpi() && !sd->isDedicatedSpi() &&
            sd->setDedicatedSpi(true))
            storage = sd;
    }

    ~SdFrameReadSession() { finish(); }

    bool finish()
    {
        if (!storage)
            return true;
        SdFat *sd = storage;
        storage = nullptr;
        if (sd->setDedicatedSpi(false))
            return true;
        // Even a failed read stop releases the bus. Restore the previous SPI mode.
        sd->setDedicatedSpi(false);
        return false;
    }

private:
    SdFat *storage = nullptr;
};
#endif

inline void fillRun(uint16_t *dst, unsigned count, uint16_t pixel)
{
    // Two identical RGB565 pixels per word. memcpy also permits a halfword-aligned destination.
    const uint32_t pair = uint32_t(pixel) * 0x10001U;
    while (count >= 4)
    {
        memcpy(dst, &pair, sizeof(pair));
        memcpy(dst + 2, &pair, sizeof(pair));
        dst += 4;
        count -= 4;
    }
    if (count >= 2)
    {
        memcpy(dst, &pair, sizeof(pair));
        dst += 2;
    }
    if (count & 1U) *dst = pixel;
}

struct EncodedStream
{
    SdBaseFile &file;
    uint8_t *buffer;
    uint32_t unread;
    const uint16_t capacity;
    uint16_t readLimit;
    const uint8_t *next = buffer;
    const uint8_t *end = buffer;

    bool useSectorTail(const AssetData::OpenFrame &frame, const AssetData::SectorTail &tail)
    {
        const uint32_t offset = frame.descriptor.payloadOffset;
        if (tail.volume != frame.volumeIndex || tail.volumeCrc != frame.volumeCrc ||
            offset < tail.offset || offset - tail.offset >= tail.size)
            return true;

        const uint16_t skip = offset - tail.offset;
        const uint16_t count = std::min<uint32_t>(unread, tail.size - skip);
        if (!file.seekSet(offset + count))
            return false;
        next = buffer + skip;
        end = next + count;
        unread -= count;
        readLimit = capacity;
        return true;
    }

    void keepSectorTail(const AssetData::OpenFrame &frame, AssetData::SectorTail &tail)
    {
        // The last partial sector is already in SdFat's cache. Keep its
        // suffix in the input buffer so an adjacent frame need not read it again.
        const uint32_t after = frame.descriptor.payloadOffset + frame.descriptor.encodedSize;
        const uint16_t inSector = after % kSdSectorBytes;
        if (!inSector)
            return;
        const uint16_t count = std::min<uint32_t>(kSdSectorBytes - inSector, file.fileSize() - after);
        if (count && file.read(buffer, count) == count)
            tail = {after, frame.volumeCrc, frame.volumeIndex, count};
    }

    bool refill()
    {
        const uint16_t size = std::min<uint32_t>(unread, readLimit);
        if (!size || file.read(buffer, size) != size)
            return false;
        unread -= size;
        readLimit = capacity;
        next = buffer;
        end = buffer + size;
        return true;
    }

    bool readByte(uint8_t &value)
    {
        if (next == end && !refill())
            return false;
        value = *next++;
        return true;
    }

    bool readU16LE(uint16_t &value)
    {
        if (end - next >= 2)
        {
            value = uint16_t(next[1]) << 8 | next[0];
            next += 2;
            return true;
        }
        uint8_t low, high;
        if (!readByte(low) || !readByte(high)) return false;
        value = uint16_t(high) << 8 | low;
        return true;
    }

    bool readRgb565(uint16_t *out, uint16_t count)
    {
        while (count)
        {
            if (next == end && !refill())
                return false;
            const uint16_t span = std::min<uint16_t>(count, (end - next) / 2);
            if (!span)
            {
                if (!readU16LE(*out++))
                    return false;
                --count;
                continue;
            }
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
            memcpy(out, next, span * sizeof(uint16_t));
            next += span * sizeof(uint16_t);
#else
            for (uint16_t i = 0; i < span; ++i, next += 2)
                out[i] = uint16_t(next[1]) << 8 | next[0];
#endif
            out += span;
            count -= span;
        }
        return true;
    }

    bool readIndexed(uint16_t *out, uint16_t count, const uint16_t *palette, uint16_t paletteCount)
    {
        while (count)
        {
            if (next == end && !refill())
                return false;
            const uint16_t span = std::min<uint16_t>(count, end - next);
            const uint8_t *src = next;
            const uint8_t *spanEnd = src + span;
            if (paletteCount == 256)
            {
                while (spanEnd - src >= 4)
                {
                    out[0] = palette[src[0]];
                    out[1] = palette[src[1]];
                    out[2] = palette[src[2]];
                    out[3] = palette[src[3]];
                    src += 4;
                    out += 4;
                }
                while (src != spanEnd)
                    *out++ = palette[*src++];
            }
            else
            {
                while (src != spanEnd)
                {
                    const uint8_t index = *src++;
                    if (index >= paletteCount)
                        return false;
                    *out++ = palette[index];
                }
            }
            next = spanEnd;
            count -= span;
        }
        return true;
    }

    // Most palette packets fit in one SD sector and one output batch. Decode
    // those directly, leaving split packets to the streaming path below.
    bool decodeIndexedPackets(uint16_t *&out, uint16_t *limit,
                              const uint16_t *palette, uint16_t paletteCount)
    {
        const uint8_t *src = next;
        while (end - src >= 2)
        {
            const uint8_t control = *src;
            const unsigned count = (control & 127U) + 1;
            if (count > static_cast<unsigned>(limit - out)) break;
            if (control & 128U)
            {
                const unsigned index = src[1];
                if (index >= paletteCount) return false;
                fillRun(out, count, palette[index]);
                src += 2;
            }
            else
            {
                if (end - src <= static_cast<int>(count)) break;
                ++src;
                for (unsigned i = 0; i < count; ++i)
                {
                    const unsigned index = *src++;
                    if (index >= paletteCount) return false;
                    out[i] = palette[index];
                }
            }
            out += count;
        }
        next = src;
        return true;
    }

    bool exhausted() const { return !unread && next == end; }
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
                   Panel *tft,
                   uint8_t *readBuffer,
                   size_t readBufferSize,
                   uint16_t *lineBuffer,
                   size_t lineBufferPixels,
                   int xmin,
                   int ymin,
                   int batchLines, uint16_t expectedWidth, uint16_t expectedHeight, SPIClass *pixelSpi,
                   const DisplayRect *crop, AssetData::SectorTail *tail, bool *transferFailed)
{
    if (transferFailed) *transferFailed = false;
    // Only panel and DMA errors are replayable. Never retry an asset or SD failure.
    const auto failTransfer = [&]() {
        if (transferFailed) *transferFailed = true;
        return false;
    };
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

    bool fullWidthDma = false;
#if defined(STM32F103xB)
    // C8 also reuses the sector tail between frames of the central animation.
    fullWidthDma = pixelSpi && xmin == 0 && !crop && descriptor.width == AssetData::kMaxWidth &&
                   descriptor.width <= tft->width() && ymin >= 0 && ymin + descriptor.height <= tft->height();
#if !defined(ARDUINO_GENERIC_F103C8TX)
    fullWidthDma = fullWidthDma && ymin == 0 && descriptor.height == AssetData::kMaxHeight;
#endif
#endif
    const bool indexed = descriptor.codec == AssetData::kCodecPal8RunLiteral;
    uint16_t *palette = reinterpret_cast<uint16_t *>(readBuffer + kSdSectorBytes);
    // Let full-width DMA consume pixels between individual SD sector reads.
    // Crops may finish early, so keep their original read-ahead limit.
    const uint16_t readCapacity = indexed || crop || fullWidthDma ? kSdSectorBytes : kDataReadBufferBytes;
    const uint16_t firstReadLimit = crop ? readCapacity
        : kSdSectorBytes - descriptor.payloadOffset % kSdSectorBytes;
    EncodedStream reader{frame.file, readBuffer, descriptor.encodedSize, readCapacity, firstReadLimit};
    bool readFromFile = true;
    if (tail)
    {
        if (fullWidthDma && !reader.useSectorTail(frame, *tail))
            return rejectDataFrame(bundleReader, address, frame);
        readFromFile = reader.unread != 0;
        tail->size = 0;
    }
#if defined(STM32F103xB) && defined(ENABLE_DEDICATED_SPI) && ENABLE_DEDICATED_SPI
    // SD uses SPI1 and TFT DMA uses SPI2. Keep sequential SD reads open only during this frame.
    SdFrameReadSession readSession(fullWidthDma && descriptor.encodedSize >= 4 * kSdSectorBytes
                                      ? bundleReader.storage() : nullptr);
#endif
    uint16_t paletteCount = 0;
    if (indexed)
    {
        uint8_t paletteCountMinusOne = 0;
        if (!reader.readByte(paletteCountMinusOne))
            return rejectDataFrame(bundleReader, address, frame);
        paletteCount = static_cast<uint16_t>(paletteCountMinusOne) + 1;
        if (!reader.readRgb565(palette, paletteCount))
            return rejectDataFrame(bundleReader, address, frame);
    }

    const auto readRunPixel = [&](uint16_t &pixel) {
        if (!indexed)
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
    if (frameFullyVisible && !panelTransferOk(*tft))
    {
        frame.file.close();
        return failTransfer();
    }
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
#if defined(ARDUINO_GENERIC_F103C8TX)
    // A short final batch bounds the wait after the last sector has been decoded.
    if (frameFullyVisible && descriptor.height == kDefaultAnimHeight && rowsPerBatch == 6)
        rowsPerBatch = 5;
    if (frameFullyVisible && indexed)
        for (unsigned i = 0; i < paletteCount; ++i)
            palette[i] = __builtin_bswap16(palette[i]);
#endif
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
        uint16_t *end = out + actualLines * descriptor.width;
        while (out != end)
        {
            if (!packetRemaining)
            {
                if (indexed && paletteCount < 256)
                {
                    uint16_t *start = out;
                    if (!reader.decodeIndexedPackets(out, end, palette, paletteCount))
                        return rejectDataFrame(bundleReader, address, frame);
                    producedPixels += out - start;
                    if (out == end) break;
                }
                uint8_t control;
                if (!reader.readByte(control)) return rejectDataFrame(bundleReader, address, frame);
                packetRemaining = (control & 0x7fU) + 1U;
                packetIsRun = (control & 0x80U) != 0;
                if (packetRemaining > pixelCount - producedPixels || (packetIsRun && !readRunPixel(runPixel)))
                    return rejectDataFrame(bundleReader, address, frame);
            }
            const uint16_t count = std::min<uint16_t>(packetRemaining, end - out);
            if (packetIsRun)
            {
                fillRun(out, count, runPixel);
            }
            else if (!(indexed ? reader.readIndexed(out, count, palette, paletteCount)
                               : reader.readRgb565(out, count)))
                return rejectDataFrame(bundleReader, address, frame);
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
            if (!panelTransferOk(*tft))
            {
                frame.file.close();
                return failTransfer();
            }
            continue;
        }
        const size_t pixels = static_cast<size_t>(outputWidth) * actualLines;
#if defined(STM32F103xB)
        // send() waits for the preceding batch before giving its buffer back.
#if defined(ARDUINO_GENERIC_F103C8TX)
        if (!dma.send(batchBuffer, pixels, indexed))
#else
        if (!dma.send(batchBuffer, pixels))
#endif
        {
            frame.file.close();
            return failTransfer();
        }
        batchBuffer = batchBuffer == lineBuffer ? lineBuffer + dmaBufferPixels : lineBuffer;
#else
        tft->writePixels(batchBuffer, pixels);
#endif
    }

    const bool complete = endRow < descriptor.height ||
                          (producedPixels == pixelCount && packetRemaining == 0 && reader.exhausted());
    if (complete && fullWidthDma && tail && readFromFile)
        reader.keepSectorTail(frame, *tail);
#if defined(STM32F103xB) && defined(ENABLE_DEDICATED_SPI) && ENABLE_DEDICATED_SPI
    if (!readSession.finish())
        return rejectDataFrame(bundleReader, address, frame);
#endif
    frame.file.close();
#if defined(STM32F103xB)
    if (!dma.finish())
        return failTransfer();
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
