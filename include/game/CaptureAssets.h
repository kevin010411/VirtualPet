#ifndef CAPTURE_ASSETS_H
#define CAPTURE_ASSETS_H

#include <stdint.h>
#include <stddef.h>
#include <SdFat.h>

class CaptureAssets
{
public:
    static constexpr int screenWidth = 128;
    static constexpr int screenHeight = 160;
    static constexpr int spriteMaxWidth = 64;
    static constexpr uint8_t maxFish = 6;
    static constexpr uint8_t noSlot = 255;
    static constexpr uint8_t stageDaysSlot = 12;

    struct Sprite
    {
        uint32_t offset;
        uint16_t transparent;
        uint8_t width;
        uint8_t height;
    };

    struct Reward
    {
        uint8_t stat;
        uint16_t participation, perPoints, coins, cap;
    };

    struct Group
    {
        uint16_t firstEffect;
        uint8_t effectCount;
    };

    struct Effect
    {
        uint8_t stat, mode;
        uint16_t limit;
        int16_t delta;
    };

    struct Scene
    {
        Sprite hook;
        Reward reward;
        uint16_t durationSeconds;
        uint16_t turnMs;
        int16_t missPoints;
        uint8_t density;
        uint8_t direction;
        uint8_t overlap;
        uint8_t hookX;
        uint8_t startY;
        uint8_t depth;
        uint8_t timerX, timerY;
        uint8_t pauseReading;
    };

    struct Card
    {
        uint32_t offset;
        uint8_t pages;
    };

    struct Target
    {
        Sprite sprite;
        int16_t points;
        uint8_t x, y, width, height;
        uint8_t speed, hitWidth, hitHeight;
        uint8_t facesLeft;
        uint8_t slot, group, collection;
    };

    ~CaptureAssets();
    bool open(SdFat *sd, uint8_t artworkSpeciesSlot = 0);
    void close();
    const Scene &scene() const { return data_.scene; }
    uint32_t targetFingerprint() const { return data_.targetFingerprint; }
    bool pickTarget(Target &target, uint8_t excludedSlot);
    bool readGroup(uint8_t slot, Group &group);
    bool readEffect(uint16_t index, Effect &effect);
    bool readBackground(uint16_t y, uint16_t rows, uint16_t *pixels);
    bool readSprite(const Sprite &sprite, uint16_t row, uint16_t rows, uint16_t *pixels);
    bool readCard(uint8_t slot, Card &card);
    bool readCardRows(const Card &card, uint8_t page, uint16_t y, uint16_t rows, uint16_t *pixels);

private:
    static constexpr uint8_t maxTargets = 64;
    static constexpr uint8_t prefixBytes = 24;
    bool readScene();
    bool read(uint32_t offset, void *destination, size_t size);
    SdBaseFile file_;
    struct Directory
    {
        Scene scene;
        uint32_t groups, effects, background, cards, targetFingerprint;
        uint16_t totalWeight;
        uint8_t targetCount, weights[maxTargets], groupCount;
        uint16_t effectCount;
    } data_ = {};
    static_assert(sizeof(Directory) == 128 && offsetof(Directory, groups) == 36 &&
                  offsetof(Directory, weights) == 59 && offsetof(Directory, effectCount) == 124,
                  "Capture directory layout differs from the SD contract.");
};

#endif
