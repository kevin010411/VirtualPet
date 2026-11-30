#include "game/CaptureAssets.h"
#include "common/AppProfile.h"

#if ENABLE_CAPTURE_GAME
#include "common/FirmwareRandom.h"
#include <type_traits>
#include <string.h>
#include "common/SdBinaryRead.h"

namespace
{
constexpr char path[] = "/capture.data";
constexpr uint32_t backgroundBytes = 2UL * CaptureAssets::screenWidth * CaptureAssets::screenHeight;
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "Capture records use little-endian integers.");
static_assert(std::is_trivially_copyable<CaptureAssets::Target>::value &&
              sizeof(CaptureAssets::Sprite) == 8 && offsetof(CaptureAssets::Sprite, width) == 6 &&
              sizeof(CaptureAssets::Target) == 24 && offsetof(CaptureAssets::Target, slot) == 18 &&
              sizeof(CaptureAssets::Scene) == 36 && offsetof(CaptureAssets::Scene, timerX) == 30 &&
              sizeof(CaptureAssets::Group) == 4 && offsetof(CaptureAssets::Group, effectCount) == 2 &&
              sizeof(CaptureAssets::Effect) == 6 && offsetof(CaptureAssets::Effect, delta) == 4 &&
              sizeof(CaptureAssets::Card) == 8 && offsetof(CaptureAssets::Card, pages) == 4,
              "Capture record wire layout changed.");
}
CaptureAssets::~CaptureAssets() { close(); }

bool CaptureAssets::open(SdFat *sd, uint8_t artworkSpeciesSlot)
{
    close();
    char artworkPath[] = "/capture_000.data";
    artworkPath[9] += artworkSpeciesSlot / 100;
    artworkPath[10] += artworkSpeciesSlot / 10 % 10;
    artworkPath[11] += artworkSpeciesSlot % 10;
    if (sd && file_.open(sd, artworkSpeciesSlot ? artworkPath : path, FILE_READ) && readScene())
        return true;
    close();
    return false;
}

bool CaptureAssets::readScene()
{
    uint8_t prefix[6];
    static_assert(std::is_trivially_copyable<Directory>::value, "Capture directory must be a fixed-width record.");
    if (!read(0, prefix, sizeof(prefix)) || memcmp(prefix, "VPCG\3\0", sizeof(prefix)) != 0 ||
        !read(prefixBytes, &data_, sizeof(data_)))
        return false;
    return data_.targetCount <= maxTargets && data_.scene.density <= maxFish;
}

void CaptureAssets::close()
{
    file_.close();
}

bool CaptureAssets::read(uint32_t offset, void *destination, size_t size)
{
    return readSdAt(file_, offset, destination, size);
}

bool CaptureAssets::pickTarget(Target &target, uint8_t excludedSlot)
{
    uint16_t weight = data_.totalWeight;
    if (excludedSlot < data_.targetCount && weight > data_.weights[excludedSlot])
        weight -= data_.weights[excludedSlot];
    else
        excludedSlot = noSlot;

    uint16_t roll = FirmwareRandom::below(weight);
    uint8_t slot = 0;
    for (; slot < data_.targetCount; ++slot)
    {
        if (slot == excludedSlot) continue;
        if (roll < data_.weights[slot]) break;
        roll -= data_.weights[slot];
    }
    return slot < data_.targetCount && read(prefixBytes + sizeof(Directory) + slot * sizeof(Target),
                                            &target, sizeof(target));
}

bool CaptureAssets::readGroup(uint8_t slot, Group &group)
{
    return read(data_.groups + slot * sizeof(group), &group, sizeof(group));
}

bool CaptureAssets::readEffect(uint16_t index, Effect &effect)
{
    return read(data_.effects + index * sizeof(effect), &effect, sizeof(effect));
}

bool CaptureAssets::readBackground(uint16_t y, uint16_t rows, uint16_t *pixels)
{
    return read(data_.background + 2UL * screenWidth * y, pixels, 2U * screenWidth * rows);
}

bool CaptureAssets::readSprite(const Sprite &sprite, uint16_t row, uint16_t rows, uint16_t *pixels)
{
    return read(sprite.offset + 2UL * sprite.width * row, pixels, 2U * sprite.width * rows);
}

bool CaptureAssets::readCard(uint8_t slot, Card &card)
{
    if (!data_.targetFingerprint)
    {
        card = {};
        return true;
    }
    return read(data_.cards + slot * sizeof(card), &card, sizeof(card));
}

bool CaptureAssets::readCardRows(const Card &card, uint8_t page, uint16_t y, uint16_t rows, uint16_t *pixels)
{
    return read(card.offset + page * backgroundBytes + 2UL * screenWidth * y,
                pixels, 2U * screenWidth * rows);
}

#endif
