#include "display/FrameDecoder.h"
#include "common/LittleEndian.h"
#include "display/FrameTiming.h"
#include "platform/TftDmaTransfer.h"
#include "TftFrameWriteSession.h"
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

    bool prefetch()
    {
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

bool openStream(SdBaseFile &file, BundleReader &bundle, uint32_t directory, uint16_t count)
{
    char path[] = "/assets/00000000.vps";
    for (unsigned digit = 0; digit < 8; ++digit)
        path[15 - digit] = "0123456789abcdef"[(directory >> (4 * digit)) & 15];
    if (file.isOpen() ? !file.seekSet(0) : !bundle.openAssetFile(path, file))
        return false;
    uint8_t header[26];
    return file.read(header, sizeof(header)) == sizeof(header) && memcmp(header, "VPS1", 4) == 0 &&
           memcmp(header + 4, bundle.bundleId().bytes, sizeof(bundle.bundleId().bytes)) == 0 &&
           LittleEndian::readU32(header + 20) == directory && LittleEndian::readU16(header + 24) == count;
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
                     Panel &tft, SPIClass *spi, AssetData::FrameReadBuffer &buffer, uint16_t *lines)
{
#if TFT_FRAME_TIMING_ENABLED
    const uint32_t started = micros();
#endif
    buffer.tail.size = 0;
    if (!address.frameIndex)
    {
        buffer.discardStreamBytes();
        if (!openStream(file, bundle, directory, frameCount))
            return false;
        buffer.streamOwner = &file;
    }
    else if (buffer.streamOwner != &file)
        return false;
    StreamInput reader{file, buffer};
    uint8_t sizeBytes[2];
    if (!reader.readBytes(sizeBytes, 2))
        return false;
    const uint16_t size = LittleEndian::readU16(sizeBytes);
    reader.remaining = size;
    uint16_t *palette = reinterpret_cast<uint16_t *>(buffer.bytes + kSdSectorBytes);
    uint8_t lastColor, mapCount;
    if (!reader.readByte(lastColor) || !reader.readByte(mapCount))
        return false;
    const unsigned colors = unsigned(lastColor) + 1;
    uint8_t *maps = reinterpret_cast<uint8_t *>(palette + colors);
    if (mapCount > 3 || colors * (2 + mapCount) > kSdSectorBytes ||
        !reader.readBytes(reinterpret_cast<uint8_t *>(palette), 2 * colors) || !reader.readBytes(maps, colors * mapCount))
        return false;

    constexpr unsigned width = AssetData::kMaxWidth, height = AssetData::kMaxHeight;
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
