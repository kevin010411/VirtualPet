#include "resources/BundleReader.h"

#include "common/LittleEndian.h"
#include "common/SdBinaryRead.h"

#include <string.h>
#include <algorithm>

namespace
{
using LittleEndian::readU16;
using LittleEndian::readU32;
constexpr uint16_t kHeader = AssetData::kFrameVolumeHeaderSize;
using AssetData::kFrameDescriptorBytes;

bool readIndex(SdBaseFile &file, uint32_t end, uint32_t base, uint16_t index,
               uint8_t *buffer, uint16_t size)
{
    return base >= kHeader && base <= end && size <= end - base &&
           index <= (end - base - size) / size && readSdAt(file, base + uint32_t(index) * size, buffer, size);
}
template<size_t Capacity, size_t PrefixSize>
void formatVolumeName(char (&target)[Capacity], const char (&prefix)[PrefixSize], uint16_t volume)
{
    static_assert(Capacity >= PrefixSize - 1 + sizeof("65535.data"), "Volume name capacity");
    char *digits = std::copy_n(prefix, PrefixSize - 1, target);
    char *end = digits;
    do {
        *end++ = static_cast<char>('0' + volume % 10);
        volume /= 10;
    } while (volume);
    std::reverse(digits, end);
    memcpy(end, ".data", sizeof(".data"));
}
} // namespace


bool BundleReader::configureBundle(const AssetData::BundleId &bundleId)
{
    descriptorBytes_ = 0;
    hasResolvedAnimation_ = false;
#if defined(SD_FAT_VERSION)
    assetDirectory_.close();
#endif
    if (sd_ == nullptr)
    {
        return recordError(AssetData::BundleError::NotConfigured, 0);
    }

    if (bundleConfigured_)
    {
        if (memcmp(bundleId_.bytes, bundleId.bytes, sizeof(bundleId_.bytes)) == 0)
            return firstError_ == AssetData::BundleError::None;
        return recordError(AssetData::BundleError::NotConfigured, 0);
    }

    bundleId_ = bundleId;
    bundleConfigured_ = true;
    return firstError_ == AssetData::BundleError::None;
}

bool BundleReader::resolveAnimation(const AssetData::AssetFrameAddress &address,
                                    AssetData::AnimationRecord &animation)
{
    if (tryResolveAnimation(address, animation))
        return true;
    return recordError(AssetData::BundleError::MissingAnimation);
}

bool BundleReader::tryResolveAnimation(const AssetData::AssetFrameAddress &address,
                                       AssetData::AnimationRecord &animation)
{
    animation = {};
    SdBaseFile file;
    Volume volume;
    const bool found = openVolume(address, 0, file, volume) && findAnimation(file, volume, address, animation);
    file.close();
    return found;
}

uint16_t BundleReader::animationVersionCount(AssetData::AssetFrameAddress address)
{
    SdBaseFile file;
    Volume volume;
    uint32_t variants;
    uint16_t count;
    const bool found = openVolume(address, 0, file, volume) && readVersionRange(file, volume, address, variants, count);
    file.close();
    return found ? count : 0;
}

const uint8_t *BundleReader::readDescriptor(SdBaseFile &file, const Volume &volume,
                                            const AssetData::AnimationRecord &record, uint16_t index)
{
    if (index >= record.frameCount || record.frameDirectoryOffset < kHeader ||
        record.frameDirectoryOffset > volume.pixelsAt ||
        record.frameCount > (volume.pixelsAt - record.frameDirectoryOffset) / kFrameDescriptorBytes)
        return nullptr;
    const uint32_t offset = record.frameDirectoryOffset + uint32_t(index) * kFrameDescriptorBytes;
    if (!descriptorBytes_ || offset != nextDescriptorOffset_)
    {
        // SdFat fetches a whole sector for one descriptor. Keep the following
        // records from that sector while pixel reads displace its cache.
        const unsigned sectorBytes = 512 - offset % 512;
        const unsigned count = std::min<unsigned>({record.frameCount - unsigned(index),
            sizeof(descriptors_) / kFrameDescriptorBytes, std::max(1U, sectorBytes / kFrameDescriptorBytes)});
        descriptorBytes_ = count * kFrameDescriptorBytes;
        if (!readSdAt(file, offset, descriptors_ + sizeof(descriptors_) - descriptorBytes_, descriptorBytes_))
        {
            descriptorBytes_ = 0;
            return nullptr;
        }
    }
    const uint8_t *data = descriptors_ + sizeof(descriptors_) - descriptorBytes_;
    descriptorBytes_ -= kFrameDescriptorBytes;
    nextDescriptorOffset_ = offset + kFrameDescriptorBytes;
    return data;
}

bool BundleReader::openFrame(const AssetData::AssetFrameAddress &address, AssetData::OpenFrame &frame)
{
    frame.file.close();
    frame.descriptor = {};
    frame.volumeIndex = 0;
    Volume volume;
    if (!openVolume(address, 0, frame.file, volume)) return false;
    AssetData::AnimationRecord record;
    if (!findAnimation(frame.file, volume, address, record))
    {
        frame.file.close();
        return recordError(AssetData::BundleError::MissingAnimation);
    }
    const uint8_t *data = readDescriptor(frame.file, volume, record, address.frameIndex);
    if (data)
    {
        auto &descriptor = frame.descriptor;
        frame.volumeIndex = readU16(data + 4);
        const uint16_t codec = readU16(data + 10);
        descriptor.width = data[6];
        descriptor.height = data[7];
        descriptor.encodedSize = readU16(data + 8);
        descriptor.codec = codec;
        descriptor.payloadOffset = readU32(data);
        if (frame.volumeIndex)
        {
            frame.file.close();
            if (!openVolume(address, frame.volumeIndex, frame.file, volume)) return false;
        }
        const uint32_t size = frame.file.fileSize();
        frame.volumeCrc = volume.crc;
        const bool validCodec = codec == AssetData::kCodecPal8RunLiteral || codec == AssetData::kCodecRgb565RunLiteral;
        if (AssetData::validFrameDimensions(descriptor.width, descriptor.height) && validCodec &&
            descriptor.encodedSize && descriptor.payloadOffset >= volume.pixelsAt && descriptor.payloadOffset <= size &&
            descriptor.encodedSize <= size - descriptor.payloadOffset && frame.file.seekSet(descriptor.payloadOffset))
            return true;
    }
    frame.file.close();
    return recordError(AssetData::BundleError::InvalidFrame, frame.volumeIndex);
}

void BundleReader::rejectDecodedFrame(const AssetData::AssetFrameAddress &address, uint16_t volume)
{
#if ENABLE_ASSET_ERROR_DETAIL
    debugAttemptAddress_ = address;
#endif
    recordError(AssetData::BundleError::DecodeFailed, volume);
}

void BundleReader::rejectInvalidLayout(uint8_t layoutId)
{
#if ENABLE_ASSET_ERROR_DETAIL
    debugAttemptAddress_ = {};
    debugAttemptAddress_.versionIndex = layoutId;
#endif
    recordError(AssetData::BundleError::InvalidPack, 0);
}

AssetData::BundleError BundleReader::firstError() const
{
    return firstError_;
}

const char *BundleReader::firstErrorResource() const
{
    return firstErrorResource_;
}

#if ENABLE_ASSET_ERROR_DETAIL
const char *BundleReader::firstErrorName() const
{
    switch (firstError_)
    {
    case AssetData::BundleError::None: return "none";
    case AssetData::BundleError::NotConfigured: return "not configured";
    case AssetData::BundleError::InvalidAddress: return "invalid address";
    case AssetData::BundleError::MissingPack: return "missing pack";
    case AssetData::BundleError::InvalidPack: return "invalid pack";
    case AssetData::BundleError::MissingAnimation: return "missing animation";
    case AssetData::BundleError::InvalidFrame: return "invalid frame";
    case AssetData::BundleError::DecodeFailed: return "decode failed";
    }
    return "unknown asset error";
}

AssetData::AssetFrameAddress BundleReader::firstErrorAddress() const
{
    return debugFirstErrorAddress_;
}
#endif


bool BundleReader::openVolume(const AssetData::AssetFrameAddress &address, uint16_t shard,
                              SdBaseFile &file, Volume &volume)
{
#if ENABLE_ASSET_ERROR_DETAIL
    debugAttemptAddress_ = address;
#endif
    if (firstError_ != AssetData::BundleError::None) return false;
    if (!bundleConfigured_) return recordError(AssetData::BundleError::NotConfigured);
    if (!AssetData::isValidFrameAddress(address)) return recordError(AssetData::BundleError::InvalidAddress);
    char path[32];
    formatVolumeName(path, "/assets/frames", shard);
    if (!openAssetFile(path, file)) return recordError(AssetData::BundleError::MissingPack, shard);
    const uint32_t size = file.fileSize();
    uint8_t header[kHeader];
    if (readSdAt(file, 0, header, sizeof(header)) && memcmp(header, "VPFRAME4", 8) == 0 &&
        memcmp(header + 8, bundleId_.bytes, 16) == 0 && readU32(header + 24) == size &&
        readU16(header + 28) == shard)
    {
        volume.scopeCount = readU16(header + 30);
        volume.pixelsAt = readU32(header + 32);
        volume.crc = readU32(header + 36);
        constexpr uint32_t kLargestIndex = kHeader + (1UL + 255UL * 8) * (8 + 96 * 6) +
                                           256UL * (65535UL * kFrameDescriptorBytes + 4096UL * 12);
        if (volume.pixelsAt >= kHeader && volume.pixelsAt <= size &&
            (shard ? !volume.scopeCount && volume.pixelsAt == kHeader
                   : volume.scopeCount > 0 && volume.scopeCount <= 1 + 255 * 8) &&
            (size <= AssetData::kMaxPackBytes || (!shard && size == volume.pixelsAt && size <= kLargestIndex)))
        {
            if (!shard && rootCrc_ != volume.crc)
            {
                rootCrc_ = volume.crc;
                descriptorBytes_ = 0;
                hasResolvedAnimation_ = false;
            }
            return true;
        }
    }
    file.close();
    return recordError(AssetData::BundleError::InvalidPack, shard);
}

bool BundleReader::openAssetFile(const char *path, SdBaseFile &file)
{
    bool opened = false;
#if defined(SD_FAT_VERSION)
    // The read-only directory belongs to the mounted bundle. Each pack
    // still opens by name and has its header checked on every access.
    if (!assetDirectory_.isOpen())
        assetDirectory_.open("/assets", FILE_READ);
    if (assetDirectory_.isDir())
        opened = file.open(&assetDirectory_, path + sizeof("/assets/") - 1, FILE_READ);
    if (!opened)
        assetDirectory_.close();
#endif
    return opened || file.open(path, FILE_READ);
}

bool BundleReader::readVersionRange(SdBaseFile &file, const Volume &volume, const AssetData::AssetFrameAddress &address,
                         uint32_t &variants, uint16_t &count)
{
    const uint16_t scope = address.speciesSlot
        ? (address.speciesSlot - 1) * AssetData::kMaxOutfitsPerSpecies + address.outfitSlot : 0;
    uint8_t data[8];
    if (scope >= volume.scopeCount || !readIndex(file, volume.pixelsAt, kHeader, scope, data, sizeof(data))) return false;
    const uint16_t first = readU16(data + 4);
    const uint16_t last = readU16(data + 6);
    if (address.animationId < first || address.animationId > last ||
        !readIndex(file, volume.pixelsAt, readU32(data), address.animationId - first, data, 6)) return false;
    variants = readU32(data);
    count = readU16(data + 4);
    return count > 0 && count <= AssetData::kMaxVersions;
}

bool BundleReader::findAnimation(SdBaseFile &file, const Volume &volume, const AssetData::AssetFrameAddress &address,
                             AssetData::AnimationRecord &record)
{
    if (hasResolvedAnimation_ && resolvedAddress_.speciesSlot == address.speciesSlot &&
        resolvedAddress_.outfitSlot == address.outfitSlot && resolvedAddress_.animationId == address.animationId &&
        resolvedAddress_.versionIndex == address.versionIndex)
    {
        record = resolvedAnimation_;
        return true;
    }
    uint32_t variants;
    uint16_t count;
    uint8_t data[12];
    if (!readVersionRange(file, volume, address, variants, count) || address.versionIndex >= count ||
        !readIndex(file, volume.pixelsAt, variants, address.versionIndex, data, sizeof(data))) return false;
    record = {readU32(data),
              readU16(data + 4), readU16(data + 6), data[8], bool(data[9]), data[10] == 1};
    const uint16_t limit = address.speciesSlot
        ? AssetData::kMaxFramesPerAnimation : AssetData::kMaxSharedFramesPerAnimation;
    if (!record.frameMs || record.frameMs > 60000 || !record.frameCount || record.frameCount > limit ||
        record.frameDirectoryOffset < kHeader || record.frameDirectoryOffset > volume.pixelsAt ||
        record.frameCount > (volume.pixelsAt - record.frameDirectoryOffset) / kFrameDescriptorBytes) return false;
    resolvedAddress_ = address;
    resolvedAnimation_ = record;
    hasResolvedAnimation_ = true;
    return true;
}

bool BundleReader::recordError(AssetData::BundleError error, uint16_t volume)
{
    if (firstError_ != AssetData::BundleError::None)
        return false;

#if defined(SD_FAT_VERSION)
    assetDirectory_.close();
#endif
    firstError_ = error;
#if ENABLE_ASSET_ERROR_DETAIL
    debugFirstErrorAddress_ = debugAttemptAddress_;
#endif
    if (error == AssetData::BundleError::NotConfigured)
        strcpy(firstErrorResource_, "asset bundle");
    else if (error == AssetData::BundleError::InvalidAddress)
        strcpy(firstErrorResource_, "asset reference");
    else
        formatVolumeName(firstErrorResource_, "frames", volume);
    return false;
}
