#include "shop/ShopConfirmation.h"
#if ENABLE_SHOP

#include <algorithm>
#include "common/SdBinaryRead.h"
#include "display/DisplayRect.h"
#include "display/Renderer.h"
#include "resources/detail/RuntimeTableReader.h"

using RuntimeTableInternal::readI16;
using RuntimeTableInternal::readU16;
using RuntimeTableInternal::readU32;

namespace
{
constexpr uint8_t commonBlocks = 6;
constexpr uint8_t maxPageBlocks = 5;
constexpr DisplayRect screen{0, 0, 128, 160};

DisplayRect clipRect(int x, int y, int width, int height, const DisplayRect &region)
{
    const int left = std::max(x, static_cast<int>(region.x));
    const int top = std::max(y, static_cast<int>(region.y));
    const int right = std::min(x + width, region.right());
    const int bottom = std::min(y + height, region.bottom());
    if (left >= right || top >= bottom) return {};
    return {static_cast<uint8_t>(left), static_cast<uint8_t>(top),
            static_cast<uint8_t>(right - left), static_cast<uint8_t>(bottom - top)};
}

class ConfirmationFile
{
public:
    ConfirmationFile(SdBaseFile &file, uint32_t start) : file(file), start(start) {}

    bool read(uint32_t offset, uint8_t *row, size_t count)
    {
        return offset <= UINT32_MAX - start && readSdAt(file, start + offset, row, count);
    }

    bool pointer(uint32_t address, uint32_t &offset)
    {
        uint8_t row[4];
        if (!read(address, row, sizeof(row))) return false;
        offset = readU32(row);
        return true;
    }

private:
    SdBaseFile &file;
    uint32_t start;
};

struct Quantity
{
    explicit Quantity(uint16_t value)
    {
        do
        {
            digits[count++] = value % 10;
            value /= 10;
        } while (value);
    }
    uint8_t at(uint8_t index) const { return digits[count - 1 - index]; }
    uint8_t digits[5] = {};
    uint8_t count = 0;
};

bool drawStamp(ConfirmationFile &file, uint32_t placement, int left, int top,
               const DisplayRect &visible, uint16_t ink, Renderer &renderer)
{
    uint8_t location[8];
    if (!file.read(placement, location, sizeof(location))) return false;
    const uint32_t bitmap = readU32(location + 4);
    if (location[2] > screen.w || location[3] > 26) return false;
    left += location[0];
    top += location[1];
    const DisplayRect bounds = clipRect(left, top, location[2], location[3], visible);
    if (!bounds.w) return true;
    const uint8_t stride = (location[2] + 7) / 8;
    uint8_t mask[16 * 26];
    if (!file.read(bitmap + (bounds.y - top) * stride, mask, bounds.h * stride)) return false;
    auto &display = renderer.pixelDisplay();
    display.startWrite();
    for (int row = 0; row < bounds.h; ++row)
    {
        int run = -1;
        for (int x = bounds.x; x <= bounds.right(); ++x)
        {
            const int column = x - left;
            const bool set = x < bounds.right() && (mask[row * stride + column / 8] & (0x80 >> (column % 8)));
            if (set && run < 0) run = x;
            if (!set && run >= 0)
            {
                display.writeFillRect(run, bounds.y + row, x - run, 1, ink);
                run = -1;
            }
        }
    }
    display.endWrite();
    return true;
}

bool drawBlock(ConfirmationFile &file, uint32_t offset, const Quantity &quantity, bool returning,
               Renderer &renderer, const DisplayRect &region)
{
    uint8_t block[28];
    if (!file.read(offset, block, sizeof(block))) return false;
    const int x = readI16(block), y = readI16(block + 2);
    const int w = block[4], h = block[5];
    if (w < 4 || w > screen.w || h < 4 || h > 26 || block[7] > 10) return false;
    const auto visible = clipRect(x, y, w, h, region);
    if (!visible.w) return true;
    const bool selected = block[6] == (returning ? 2 : 1);
    if (block[6])
    {
        auto &display = renderer.pixelDisplay();
        auto fill = [&](int left, int top, int width, int height, uint16_t color) {
            const auto r = clipRect(left, top, width, height, visible);
            if (r.w) display.writeFillRect(r.x, r.y, r.w, r.h, color);
        };
        display.startWrite();
        if (selected) fill(x, y, w, h, readU16(block + 8));
        else
        {
            const uint16_t border = readU16(block + 16);
            fill(x, y, w, 1, border);
            fill(x, y + h - 1, w, 1, border);
            fill(x, y + 1, 1, h - 2, border);
            fill(x + w - 1, y + 1, 1, h - 2, border);
        }
        display.endWrite();
    }
    // The exporter lays out one variant per sequence of decimal advance widths.
    uint32_t variant = 0;
    offset += sizeof(block);
    if (block[7])
    {
        for (uint8_t i = 0; i < quantity.count; ++i)
            variant = 1 + block[18 + quantity.at(i)] + variant * block[7];
    }
    uint32_t plan;
    uint8_t counts[2];
    if (!file.pointer(offset + 4 * variant, plan) || !file.read(plan, counts, sizeof(counts))) return false;
    uint32_t next = plan + sizeof(counts);
    const uint16_t colors[] = {readU16(block + 14), readU16(block + (selected ? 12 : 10))};
    for (uint8_t layer = 0; layer < 2; ++layer)
    {
        for (uint8_t remaining = counts[layer]; remaining;)
        {
            uint8_t ops[8][5];
            const uint8_t count = std::min<uint8_t>(remaining, 8);
            if (!file.read(next, reinterpret_cast<uint8_t *>(ops), count * 5U)) return false;
            for (uint8_t i = 0; i < count; ++i)
            {
                uint32_t placement = readU32(ops[i] + 1);
                if (ops[i][0] != UINT8_MAX)
                {
                    if (ops[i][0] >= quantity.count) return false;
                    placement += 8U * quantity.at(ops[i][0]);
                }
                if (!drawStamp(file, placement, x, y, visible, colors[layer], renderer)) return false;
            }
            remaining -= count;
            next += count * 5U;
        }
    }
    return true;
}
}

bool drawShopConfirmation(SdBaseFile &file, uint32_t offset, uint16_t entry, bool returning,
                          uint16_t owned, ShopConfirmationNotice notice, Renderer &renderer,
                          const AssetData::AssetFrameAddress &background, bool buttonsOnly)
{
    ConfirmationFile source(file, offset);
    const Quantity quantity(owned);
    uint32_t blocks[2 + maxPageBlocks];
    uint8_t blockCount = 1;
    if (!source.pointer(4, blocks[0])) return false;
    if (notice != ShopConfirmationNotice::None &&
        !source.pointer(4 + 4U * static_cast<uint8_t>(notice), blocks[blockCount++]))
        return false;

    uint32_t page;
    uint8_t count, offsets[maxPageBlocks * 4];
    if (!source.pointer(4 + 4U * (commonBlocks + entry), page) || !source.read(page, &count, 1) ||
        (count != 4 && count != 5) || !source.read(page + 1, offsets, count * 4U)) return false;
    for (uint8_t index = 0; index < count; ++index)
        blocks[blockCount++] = readU32(offsets + 4 * index);

    const auto paint = [&](const DisplayRect &region) {
        if (!renderer.ShowDataFrame(background, 0, 0, 12, screen.w, screen.h, buttonsOnly ? &region : nullptr))
            return false;
        for (uint8_t index = 0; index < blockCount; ++index)
            if (!drawBlock(source, blocks[index], quantity, returning, renderer, region)) return false;
        return true;
    };
    if (!buttonsOnly) return paint(screen);

    // Restore each button's region in layer order so moved buttons can overlap other text.
    for (uint8_t index = blockCount - 2; index < blockCount; ++index)
    {
        uint8_t bounds[6];
        if (!source.read(blocks[index], bounds, sizeof(bounds))) return false;
        const auto region = clipRect(readI16(bounds), readI16(bounds + 2), bounds[4], bounds[5], screen);
        if (region.w && !paint(region)) return false;
    }
    return true;
}

#endif
