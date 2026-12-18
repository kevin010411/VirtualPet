#ifndef BUNDLE_READER_H
#define BUNDLE_READER_H

#include <Arduino.h>
#include <SdFat.h>
#include "common/AppProfile.h"

namespace AssetData
{
constexpr uint8_t kCodecPal8RunLiteral = 1;
constexpr uint8_t kCodecRgb565RunLiteral = 2;
constexpr uint16_t kFrameVolumeHeaderSize = 40;
constexpr uint8_t kFrameDescriptorBytes = 12;
constexpr uint16_t kMaxRuntimeAnimationId = 96;
constexpr uint16_t kMaxFramesPerAnimation = 256;
// Shared Layout products include one image for every numeric segment.
constexpr uint16_t kMaxSharedFramesPerAnimation = 1633;
constexpr uint16_t kMaxVersions = 256;
constexpr uint8_t kMaxOutfitsPerSpecies = 8;
constexpr uint16_t kMaxWidth = 128;
constexpr uint16_t kMaxHeight = 160;
constexpr uint32_t kMaxPackBytes = 20UL * 1024UL * 1024UL;
constexpr size_t kDataReadBufferBytes = 1024;

constexpr bool validFrameDimensions(uint16_t width, uint16_t height)
{
    return (width == 12 && height == 12) ||
           (width >= 16 && width <= kMaxWidth && height >= 16 && height <= kMaxHeight &&
            height % 16 == 0);
}

struct BundleId
{
    uint8_t bytes[16] = {};
};

struct AssetFrameAddress
{
    uint8_t speciesSlot = 0;
    uint8_t outfitSlot = 0;
    uint16_t animationId = 0;
    uint8_t versionIndex = 0;
    uint16_t frameIndex = 0;
};

constexpr bool isValidFrameAddress(const AssetFrameAddress &address)
{
    return ((address.speciesSlot == 0 && address.outfitSlot == 0) ||
            (address.speciesSlot > 0 && address.outfitSlot > 0 &&
             address.outfitSlot <= kMaxOutfitsPerSpecies)) &&
           address.animationId > 0 &&
           address.animationId <= kMaxRuntimeAnimationId &&
           address.versionIndex < kMaxVersions;
}

struct AnimationRecord
{
    uint32_t frameDirectoryOffset = 0;
    uint16_t frameCount = 0;
    uint16_t frameMs = 0;
    uint8_t layoutId = 0;
    bool fullScreen = false;
    bool hasStream = false;
};

struct FrameDescriptor
{
    uint8_t codec = 0;
    uint16_t width = 0;
    uint16_t height = 0;
    uint32_t payloadOffset = 0;
    uint32_t encodedSize = 0;
};

struct OpenFrame
{
    SdBaseFile file;
    FrameDescriptor descriptor;
    uint32_t volumeCrc = 0;
    uint16_t volumeIndex = 0;
};

struct SectorTail
{
    uint32_t offset = 0;
    uint32_t volumeCrc = 0;
    uint16_t volume = 0;
    uint16_t size = 0;
};

// The two largest C8 shop profiles use the indexed path and VPS1.
// Do not charge these profiles for manipulating unused stream flags.
#if defined(ARDUINO_GENERIC_F103C8TX) && ENABLE_SHOP && (ENABLE_EVENT_LINKS || ENABLE_CAPTURE_GAME)
#define VP_INDEXED_ONLY_CENTER 1
#else
#define VP_INDEXED_ONLY_CENTER 0
#endif
struct FrameReadBuffer
{
    alignas(uint16_t) uint8_t bytes[kDataReadBufferBytes] = {};
    SectorTail tail;
#if VP_INDEXED_ONLY_CENTER
    uint16_t begin = 0, end = 0;
    static constexpr bool holdStream = false, holdReady = false;
    void setHoldStream(bool) {}
    void setHoldReady(bool) {}
#else
    // The input window never exceeds one 512-byte SD sector. Share the
    // existing end word with the stream flags to keep the C8 RAM budget.
    FrameReadBuffer() : end(0), holdStream(false), holdReady(false) {}
    uint16_t begin = 0;
    uint16_t end : 14;
    uint16_t holdStream : 1;
    uint16_t holdReady : 1;
    void setHoldStream(bool value) { holdStream = value; }
    void setHoldReady(bool value) { holdReady = value; }
#endif
#if defined(ENABLE_TFT_FRAME_TIMING) && ENABLE_TFT_FRAME_TIMING && defined(STM32F103xB)
    uint32_t prefetchUs = 0;
#endif
    const SdBaseFile *streamOwner = nullptr;
    // SD scratch can be borrowed without disturbing the pixels on the panel.
    void releaseStreamBytes() { begin = end = 0; streamOwner = nullptr; }
    void discardStreamBytes() { releaseStreamBytes(); setHoldReady(false); }
};

enum class BundleError : uint8_t
{
    None,
    NotConfigured,
    InvalidAddress,
    MissingPack,
    InvalidPack,
    MissingAnimation,
    InvalidFrame,
    DecodeFailed,
};
} // namespace AssetData

class BundleReader
{
public:
    explicit BundleReader(SdFat *sd) : sd_(sd) {}
#if defined(SD_FAT_VERSION)
    ~BundleReader() { assetDirectory_.close(); }
#endif

    bool configureBundle(const AssetData::BundleId &bundleId);
    bool resolveAnimation(const AssetData::AssetFrameAddress &address,
                          AssetData::AnimationRecord &animation);
    bool tryResolveAnimation(const AssetData::AssetFrameAddress &address,
                             AssetData::AnimationRecord &animation);
    uint16_t animationVersionCount(AssetData::AssetFrameAddress address);
    bool openFrame(const AssetData::AssetFrameAddress &address,
                   AssetData::OpenFrame &frame);
    SdFat *storage() const { return sd_; }
    const AssetData::BundleId &bundleId() const { return bundleId_; }
    bool openAssetFile(const char *path, SdBaseFile &file);
    void rejectDecodedFrame(const AssetData::AssetFrameAddress &address, uint16_t volume = 0);
    void rejectInvalidLayout(uint8_t layoutId);

    AssetData::BundleError firstError() const;
    const char *firstErrorResource() const;
#if ENABLE_ASSET_ERROR_DETAIL
    const char *firstErrorName() const;
    AssetData::AssetFrameAddress firstErrorAddress() const;
#endif

private:
    struct Volume { uint32_t pixelsAt; uint32_t crc; uint16_t scopeCount; };
    bool openVolume(const AssetData::AssetFrameAddress &address, uint16_t shard, SdBaseFile &file, Volume &volume);
    bool readVersionRange(SdBaseFile &file, const Volume &volume, const AssetData::AssetFrameAddress &address,
               uint32_t &variants, uint16_t &count);
    bool findAnimation(SdBaseFile &file, const Volume &volume, const AssetData::AssetFrameAddress &address,
                   AssetData::AnimationRecord &result);
    const uint8_t *readDescriptor(SdBaseFile &file, const Volume &volume,
                                  const AssetData::AnimationRecord &record, uint16_t index);
    bool recordError(AssetData::BundleError error, uint16_t volume = 0);

    SdFat *sd_;
#if defined(SD_FAT_VERSION)
    SdBaseFile assetDirectory_;
#endif
    AssetData::BundleId bundleId_;
    AssetData::AssetFrameAddress resolvedAddress_ = {};
    AssetData::AnimationRecord resolvedAnimation_ = {};
    uint8_t descriptors_[8 * AssetData::kFrameDescriptorBytes];
    uint32_t nextDescriptorOffset_ = 0;
    uint32_t rootCrc_ = 0;
    // Keep byte-sized state together so the address and descriptor cache
    // don't each require a separate alignment gap on Cortex-M3.
    bool bundleConfigured_ = false;
    bool hasResolvedAnimation_ = false;
    uint8_t descriptorBytes_ = 0;
    AssetData::BundleError firstError_ = AssetData::BundleError::None;
    char firstErrorResource_[20] = {};
#if ENABLE_ASSET_ERROR_DETAIL
    AssetData::AssetFrameAddress debugAttemptAddress_ = {};
    AssetData::AssetFrameAddress debugFirstErrorAddress_ = {};
#endif
};

#endif
