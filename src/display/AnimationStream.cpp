#include "display/FrameDecoder.h"
#include "common/LittleEndian.h"
#include "display/FrameTiming.h"
#include "platform/TftDmaTransfer.h"
#include "TftFrameWriteSession.h"
#include "SdFrameReadSession.h"
#include <algorithm>
#include <string.h>

namespace FrameDecoder
{
#if defined(STM32F103xB)
namespace
{
constexpr unsigned kSdSectorBytes = 512;

struct StreamInput
{
    SdBaseFile &file;
    AssetData::FrameReadBuffer &buffer;
    unsigned remaining = 2; // First read the frame length, then its bounded payload.

    const uint8_t *ahead = nullptr;
    unsigned queued = 0;
    bool prefetch()
    {
        if (kCenterStreams && queued)
        {
            memcpy(buffer.bytes, ahead, kSdSectorBytes);
            buffer.begin = 0;
            buffer.end = kSdSectorBytes;
            queued -= kSdSectorBytes;
            ahead += kSdSectorBytes;
            return true;
        }
        const unsigned available = buffer.end - buffer.begin;
        const uint32_t pos = file.curPosition();
        const unsigned count = std::min<uint32_t>({kSdSectorBytes - available,
            kSdSectorBytes - pos % kSdSectorBytes, file.fileSize() - pos});
        if (!count)
            return true;
        memmove(buffer.bytes, buffer.bytes + buffer.begin, available);
        buffer.begin = 0;
        buffer.end = available;
        if (file.read(buffer.bytes + available, count) != int(count))
            return false;
        buffer.end += count;
        return true;
    }

    bool readByte(uint8_t &value)
    {
        if (!remaining || (buffer.begin == buffer.end && (!prefetch() || buffer.begin == buffer.end)))
            return false;
        value = buffer.bytes[buffer.begin++];
        --remaining;
        return true;
    }

    bool readBytes(uint8_t *out, unsigned count)
    {
        if (count > remaining)
            return false;
        remaining -= count;
        while (count)
        {
            if (buffer.begin == buffer.end && (!prefetch() || buffer.begin == buffer.end))
                return false;
            const unsigned span = std::min<unsigned>(buffer.end - buffer.begin, count);
            memcpy(out, buffer.bytes + buffer.begin, span);
            buffer.begin += span;
            out += span;
            count -= span;
        }
        return true;
    }
};

bool openStream(SdBaseFile &file, BundleReader &bundle, uint32_t directory, uint16_t count, bool fullScreen, bool &enhanced)
{
    char path[] = "/assets/00000000.vps";
    for (unsigned digit = 0; digit < 8; ++digit)
        path[15 - digit] = "0123456789abcdef"[(directory >> (4 * digit)) & 15];
    if (file.isOpen() ? !file.seekSet(0) : !bundle.openAssetFile(path, file))
        return false;
    uint8_t header[26];
    if (file.read(header, sizeof(header)) != sizeof(header)) return false;
    enhanced = kCenterStreams && memcmp(header, "VP3H", 4) == 0;
    return (enhanced || memcmp(header, fullScreen ? "VPS1" : "VPS3", 4) == 0) &&
           memcmp(header + 4, bundle.bundleId().bytes, sizeof(bundle.bundleId().bytes)) == 0 &&
           LittleEndian::readU32(header + 20) == directory && LittleEndian::readU16(header + 24) == count;
}

bool drawFullFrame(StreamInput &reader, Panel &tft, SPIClass *spi, uint16_t *lines, unsigned top,
                unsigned height, uint32_t &transferUs, bool paired)
{
    auto *palette = reinterpret_cast<uint16_t *>(reader.buffer.bytes + kSdSectorBytes);
    if (!reader.readBytes(reinterpret_cast<uint8_t *>(palette), paired ? 448 : 384)) return false;
    TftFrameWriteSession window(&tft, true, 0, top, 128, height);
    if (!panelTransferOk(tft)) return false;
    TftDmaTransfer dma(spi);
    if (!dma.active()) return false;
    unsigned repeat = 0, literal = 0, copy = 0;
    uint16_t pixel = 0;
    // Keep the unread sectors out of both DMA buffers.
    constexpr unsigned capacity = kStreamBatch;
    uint16_t *dst = lines;
    const unsigned pixels = 128 * height;
    for (unsigned offset = 0; offset < pixels; offset += capacity)
    {
        const unsigned batch = std::min(capacity, pixels - offset);
        unsigned used = 0;
        while (used < batch)
        {
            if (repeat)
            {
                unsigned count = std::min(repeat, batch - used);
                std::fill_n(dst + used, count, pixel);
                used += count;
                repeat -= count;
            }
            else if (copy)
            {
                // The previous row is either in this batch or at the tail
                // of the other DMA buffer. Never read panel memory.
                const unsigned count = std::min(copy, batch - used);
                for (unsigned i = 0; i < count; ++i)
                {
                    const uint16_t *src = dst + used;
                    if (dst == lines && used < 128) src += 2 * capacity;
                    pixel = src[-128];
#if !defined(ARDUINO_GENERIC_F103C8TX)
                    if (used < 128) pixel = __builtin_bswap16(pixel);
#endif
                    dst[used++] = pixel;
                }
                copy -= count;
            }
            else if (literal)
            {
                unsigned count = std::min(literal, batch - used);
                if (!reader.readBytes(reinterpret_cast<uint8_t *>(dst + used), 2 * count)) return false;
                used += count;
                literal -= count;
                pixel = dst[used - 1];
            }
            else
            {
                if (reader.buffer.begin == reader.buffer.end && !reader.prefetch()) return false;
                const uint8_t *src = reader.buffer.bytes + reader.buffer.begin;
                const unsigned available = std::min<unsigned>(reader.remaining, reader.buffer.end - reader.buffer.begin);
                if (!available) return false;
                unsigned n = 0;
                while (n < available && used < batch && src[n] < 192)
                {
                    const uint8_t op = src[n++];
                    if (paired && op < 32)
                    {
                        if (used + 2 > batch) return false;
                        dst[used++] = pixel += palette[op];
                        dst[used++] = pixel += palette[192 + op];
                    }
                    else
                        dst[used++] = pixel = palette[op] + (op < 96 ? 0 : pixel);
                }
                reader.buffer.begin += n;
                reader.remaining -= n;
                if (used == batch || n == available) continue;
                const uint8_t op = src[n];
                ++reader.buffer.begin;
                --reader.remaining;
                if (op == 223)
                {
                    uint8_t length;
                    if (offset + used < 128 || !reader.readByte(length)) return false;
                    copy = length + 3;
                }
                else if (op < 223) literal = op - 191;
                else
                {
                    repeat = op - 223;
                    if (op == 255)
                    {
                        uint8_t length;
                        if (!reader.readByte(length)) return false;
                        repeat += length;
                    }
                }
            }
        }
#if !defined(ARDUINO_GENERIC_F103C8TX)
        for (unsigned i = 0; i < batch; ++i) dst[i] = __builtin_bswap16(dst[i]);
        if (!dma.send(dst, batch)) return false;
#else
        if (!dma.send(dst, batch, true)) return false;
#endif
        // While SPI2 drains this batch, request the next sector on SPI1.
        // Only read sectors needed by this frame. Leave the final partial
        // sector to prefetch() so its tail survives the frame boundary.
        if (!reader.queued && reader.remaining >= kSdSectorBytes + reader.buffer.end - reader.buffer.begin)
        {
            auto *next = reinterpret_cast<uint8_t *>(lines + 2 * capacity);
            if (reader.file.read(next, kSdSectorBytes) != int(kSdSectorBytes)) return false;
            reader.ahead = next;
            reader.queued = kSdSectorBytes;
        }
        dst = dst == lines ? lines + capacity : lines;
    }
    if (copy || repeat || literal || reader.remaining || !dma.finish()) return false;
    window.finish();
    if (!panelTransferOk(tft)) return false;
#if TFT_FRAME_TIMING_ENABLED
    transferUs += dma.transferUs();
#else
    (void)transferUs;
#endif
    return true;
}

bool patchRow(StreamInput &reader, uint8_t *row, uint8_t lastColor)
{
    uint8_t patches;
    if (!reader.readByte(patches))
        return false;
    unsigned end = 0;
    while (patches--)
    {
        uint8_t x, op;
        if (!reader.readByte(x) || !reader.readByte(op))
            return false;
        const unsigned count = (op & 127) + 1;
        if (x < end || x + count > AssetData::kMaxWidth)
            return false;
        end = x + count;
        if (op & 128)
        {
            uint8_t color;
            if (!reader.readByte(color) || color > lastColor)
                return false;
            memset(row + x, color, count);
        }
        else if (!reader.readBytes(row + x, count))
            return false;
    }
    return true;
}
}

bool showStreamFrame(SdBaseFile &file, BundleReader &bundle, uint32_t directory,
                     uint16_t frameCount, const AssetData::AssetFrameAddress &address,
                     Panel &tft, SPIClass *spi, AssetData::FrameReadBuffer &buffer, uint16_t *lines,
                     unsigned top, bool fullScreen, uint32_t &resume, uint16_t prefetched, uint8_t height)
{
#if TFT_FRAME_TIMING_ENABLED
    // Idle reads are part of this frame's cost, even if an intervening
    // layout draw forced a re-read of the prefetched sectors.
    const uint32_t started = micros() - (prefetched ? buffer.prefetchUs : 0);
#endif
    if (!kCenterStreams && !fullScreen) return false;
    buffer.tail.size = 0;
    const bool cached = kCenterStreams && address.frameIndex && buffer.streamOwner == &file;
    // Consume the previous success before any fallible operation, including
    // seek and header reads. A failed frame must never authorize a HOLD.
    const bool canHold = address.frameIndex && buffer.holdReady;
    const uint32_t previousEnd = resume;
    if (kCenterStreams) resume = 0;
    buffer.setHoldReady(false);
    if (!address.frameIndex)
    {
        buffer.discardStreamBytes();
        bool enhanced = false;
        if (!openStream(file, bundle, directory, frameCount, fullScreen, enhanced))
            return false;
        buffer.setHoldStream(enhanced);
        buffer.streamOwner = &file;
    }
    else if (buffer.holdStream && !previousEnd) return false;
    else if (buffer.streamOwner != &file)
    {
        if (!kCenterStreams || !previousEnd || !file.isOpen()) return false;
        // Button draws share the input workspace and can displace the unread sector tail.
        if (!file.seekSet(previousEnd)) return false;
        buffer.releaseStreamBytes();
        buffer.streamOwner = &file;
    }
    StreamInput reader{file, buffer};
    reader.ahead = reinterpret_cast<uint8_t *>(lines + 2 * kStreamBatch);
    reader.queued = cached ? prefetched : 0;
    const uint32_t start = file.curPosition() - (buffer.end - buffer.begin) - reader.queued;
    uint8_t sizeBytes[2];
    if (!reader.readBytes(sizeBytes, 2))
        return false;
    const uint16_t size = LittleEndian::readU16(sizeBytes);
    reader.remaining = size;
    const bool enhanced = kCenterStreams && buffer.holdStream;
    if (enhanced || !fullScreen)
    {
#if defined(ENABLE_DEDICATED_SPI) && ENABLE_DEDICATED_SPI
        SdFrameReadSession session(bundle.storage());
#endif
        uint32_t transferUs = 0;
        uint8_t mode = 0;
        if (enhanced)
        {
            if (!reader.readByte(mode) || mode > 2) return false;
        }
        else if (height != 96) return false;
        if (mode == 2)
        {
            if (!canHold || reader.remaining) return false;
        }
        else if (!drawFullFrame(reader, tft, spi, lines, top, height, transferUs, mode == 1))
            return false;
#if defined(ENABLE_DEDICATED_SPI) && ENABLE_DEDICATED_SPI
        if (!session.finish()) return false;
#endif
#if TFT_FRAME_TIMING_ENABLED
        recordFrameTiming(address, {0, 128, height, 0, size}, transferUs, micros() - started);
#endif
        if (kCenterStreams) resume = start + 2 + size;
        if (enhanced) buffer.setHoldReady(true);
        if (reader.queued) buffer.discardStreamBytes();
        return true;
    }
    if (kCenterStreams) resume = start + 2 + size;
    uint16_t *palette = reinterpret_cast<uint16_t *>(buffer.bytes + kSdSectorBytes);
    uint8_t lastColor, mapCount;
    if (!reader.readByte(lastColor) || !reader.readByte(mapCount))
        return false;
    const unsigned colors = unsigned(lastColor) + 1;
    uint8_t *maps = reinterpret_cast<uint8_t *>(palette + colors);
    if (mapCount > 3 || colors * (2 + mapCount) > kSdSectorBytes ||
        !reader.readBytes(reinterpret_cast<uint8_t *>(palette), 2 * colors) || !reader.readBytes(maps, colors * mapCount))
        return false;

    constexpr unsigned width = AssetData::kMaxWidth;
    height = AssetData::kMaxHeight;
    constexpr unsigned shortRows = 2;
    constexpr unsigned longRows = kWorkingBatchLines - shortRows;
    TftFrameWriteSession window(&tft, true, 0, 0, width, height);
    if (!panelTransferOk(tft)) return false;
    TftDmaTransfer dma(spi);
    if (!dma.active())
        return false;
    uint8_t indices[width] = {};
    uint8_t control = 0;
    unsigned remaining = 0;
    uint16_t *batch = lines;
    for (unsigned y = 0; y < height;)
    {
        const unsigned rows = std::min(batch == lines ? shortRows : longRows, height - y);
        uint16_t *out = batch;
        for (unsigned row = 0; row < rows; ++row)
        {
            if (!remaining)
            {
                if (!reader.readByte(control) || (control & 3) > mapCount ||
                    ((control & 128) && (control & 124)))
                    return false;
                remaining = ((control >> 2) & 31) + 1;
            }
            --remaining;
            const unsigned table = control & 3;
            if (table)
            {
                const uint8_t *map = maps + (table - 1) * colors;
                for (uint8_t &i : indices)
                    i = map[i];
            }
            if ((control & 128) && !patchRow(reader, indices, lastColor))
                return false;
            for (uint8_t i : indices)
            {
                if (i > lastColor)
                    return false;
                *out++ = palette[i];
            }
        }
        if (!dma.send(batch, rows * width))
            return false;
        // Use the long DMA transfer to fetch the next compressed sector on SPI1.
        if (rows == longRows && !reader.prefetch())
            return false;
        batch = batch == lines ? lines + shortRows * width : lines;
        y += rows;
    }
    if (remaining || reader.remaining != 0 || !dma.finish())
        return false;
    window.finish();
#if TFT_FRAME_TIMING_ENABLED
    const AssetData::FrameDescriptor descriptor{0, width, height, 0, size};
    recordFrameTiming(address, descriptor, dma.transferUs(), micros() - started);
#endif
    return true;
}
#endif
} // namespace FrameDecoder
