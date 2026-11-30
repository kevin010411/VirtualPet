#include "resources/BundleReader.h"

#include "common/LittleEndian.h"
#include "common/SdBinaryRead.h"

#include <string.h>
#include "common/CopyResourceName.h"
#include "common/TextBuffer.h"

namespace
{
constexpr uint8_t kMagic[8] = {'V', 'P', 'A', 'D', 'A', 'T', 'A', 0};

using LittleEndian::readU16;
using LittleEndian::readU32;

int compareAnimationKey(const AssetData::AnimationRecord &left,
                        const AssetData::AssetFrameAddress &right)
{
    if (left.outfitSlot != right.outfitSlot)
        return left.outfitSlot < right.outfitSlot ? -1 : 1;
    if (left.animationId != right.animationId)
        return left.animationId < right.animationId ? -1 : 1;
    if (left.versionIndex != right.versionIndex)
        return left.versionIndex < right.versionIndex ? -1 : 1;
    return 0;
}

} // namespace

struct BundleReader::PackHeader
{
    uint16_t version;
    uint8_t packKind;
    uint32_t fileSize, animationCount, frameCount, frameTableOffset, payloadOffset;
};

BundleReader::BundleReader(SdFat *sd, uint8_t *scratch, size_t scratchSize)
    : sd_(sd), scratch_(scratch), scratchSize_(scratchSize)
{
}

bool BundleReader::configureBundle(const AssetData::BundleId &bundleId)
{
    if (sd_ == nullptr || scratch_ == nullptr ||
        scratchSize_ < AssetData::kIoScratchBytes)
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
    return recordError(AssetData::BundleError::MissingAnimation, address.speciesSlot);
}

bool BundleReader::tryResolveAnimation(const AssetData::AssetFrameAddress &address,
                                       AssetData::AnimationRecord &animation)
{
    animation = AssetData::AnimationRecord{};
    SdBaseFile file;
    PackHeader header;
    if (!openPack(address, file, header))
        return false;

    const bool found = findAnimation(file, header, address, animation);
    file.close();
    return found;
}

uint16_t BundleReader::animationVersionCount(AssetData::AssetFrameAddress address)
{
    SdBaseFile file;
    PackHeader header;
    if (!openPack(address, file, header))
        return 0;

    AssetData::AnimationRecord last;
    address.versionIndex = AssetData::kMaxVersions - 1;
    const bool found = findAnimationAtOrBefore(file, header, address, last);
    file.close();
    if (!found || last.outfitSlot != address.outfitSlot || last.animationId != address.animationId)
        return 0;

    // Exported versions within an outfit and animation are dense and zero-based.
    return static_cast<uint16_t>(last.versionIndex) + 1;
}

bool BundleReader::openFrame(const AssetData::AssetFrameAddress &address,
                             AssetData::OpenFrame &frame)
{
    frame.file.close();
    frame.descriptor = AssetData::FrameDescriptor{};
    frame.animationFrameCount = 0;
    frame.frameMs = 0;

    PackHeader header;
    if (!openPack(address, frame.file, header))
        return false;

    AssetData::AnimationRecord animation;
    if (!findAnimation(frame.file, header, address, animation))
    {
        frame.file.close();
        return recordError(AssetData::BundleError::MissingAnimation, address.speciesSlot);
    }
    if (address.frameIndex >= animation.frameCount)
    {
        frame.file.close();
        return recordError(AssetData::BundleError::InvalidFrame, address.speciesSlot);
    }

    const uint32_t descriptorIndex = animation.firstFrame + address.frameIndex;
    if (!readDescriptor(frame.file, header, descriptorIndex, frame.descriptor) ||
        !frame.file.seekSet(frame.descriptor.payloadOffset))
    {
        frame.file.close();
        return recordError(AssetData::BundleError::InvalidFrame, address.speciesSlot);
    }

    frame.animationFrameCount = animation.frameCount;
    frame.frameMs = animation.frameMs;
    return true;
}

void BundleReader::rejectDecodedFrame(const AssetData::AssetFrameAddress &address)
{
#if ENABLE_DEBUG
    debugAttemptAddress_ = address;
#endif
    recordError(AssetData::BundleError::DecodeFailed, address.speciesSlot);
}

void BundleReader::rejectInvalidLayout(uint8_t layoutId)
{
#if ENABLE_DEBUG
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

#if ENABLE_DEBUG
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

bool BundleReader::buildPackPath(uint8_t speciesSlot, char *path, size_t pathSize) const
{
    TextBuffer output(path, pathSize);
    if (speciesSlot == 0)
        return output.append("/assets/shared.data") && output.ok();
    return output.append("/assets/species_") && output.appendUnsigned(speciesSlot) &&
           output.append(".data") && output.ok();
}

bool BundleReader::openPack(const AssetData::AssetFrameAddress &address, SdBaseFile &file, PackHeader &header)
{
#if ENABLE_DEBUG
    debugAttemptAddress_ = address;
#endif
    if (firstError_ != AssetData::BundleError::None) return false;
    const uint8_t speciesSlot = address.speciesSlot;
    if (!bundleConfigured_) return recordError(AssetData::BundleError::NotConfigured, speciesSlot);
    if (!AssetData::isValidFrameAddress(address)) return recordError(AssetData::BundleError::InvalidAddress, speciesSlot);

    char path[32];
    if (!buildPackPath(speciesSlot, path, sizeof(path)))
        return recordError(AssetData::BundleError::InvalidAddress, speciesSlot);

    if (!file.open(path, FILE_READ))
        return recordError(AssetData::BundleError::MissingPack, speciesSlot);

    header.fileSize = file.fileSize();
    if (header.fileSize >= AssetData::kHeaderSize && header.fileSize <= AssetData::kMaxPackBytes &&
        readHeader(file, speciesSlot, header)) return true;
    file.close();
    return recordError(AssetData::BundleError::InvalidPack, speciesSlot);
}

bool BundleReader::readHeader(SdBaseFile &file, uint8_t speciesSlot, PackHeader &header)
{
    if (!readSdAt(file, 0, scratch_, AssetData::kHeaderSize)) return false;
    const uint8_t *data = scratch_;
    header.version = readU16(data + 8);
    header.packKind = data[12];
    header.animationCount = readU32(data + 36);
    header.frameCount = readU32(data + 40);
    const uint8_t expectedKind = speciesSlot == 0 ? AssetData::kPackKindShared : AssetData::kPackKindSpecies;
    if (memcmp(data, kMagic, sizeof(kMagic)) != 0 ||
        (header.version != AssetData::kVersion && header.version != AssetData::kFullScreenVersion) ||
        readU16(data + 10) != AssetData::kHeaderSize || header.packKind != expectedKind ||
        data[13] != speciesSlot || memcmp(data + 16, bundleId_.bytes, sizeof(bundleId_.bytes)) != 0 ||
        readU32(data + 32) != header.fileSize ||
        header.animationCount == 0 || header.animationCount > AssetData::kMaxAnimationRecords ||
        header.frameCount == 0 || header.frameCount > AssetData::kMaxFrameDescriptors ||
        readU16(data + 56) != AssetData::kAnimationRecordSize ||
        readU16(data + 58) != AssetData::kFrameRecordSize)
        return false;

    header.frameTableOffset = AssetData::kHeaderSize + header.animationCount * AssetData::kAnimationRecordSize;
    header.payloadOffset = header.frameTableOffset + header.frameCount * AssetData::kFrameRecordSize;
    return readU32(data + 44) == AssetData::kHeaderSize &&
           readU32(data + 48) == header.frameTableOffset &&
           readU32(data + 52) == header.payloadOffset && header.payloadOffset < header.fileSize;
}

bool BundleReader::findAnimation(SdBaseFile &file,
                                 const PackHeader &header,
                                 const AssetData::AssetFrameAddress &address,
                                 AssetData::AnimationRecord &animation)
{
    if (hasResolvedAnimation_ &&
        resolvedAddress_.speciesSlot == address.speciesSlot &&
        resolvedAddress_.outfitSlot == address.outfitSlot &&
        resolvedAddress_.animationId == address.animationId &&
        resolvedAddress_.versionIndex == address.versionIndex)
    {
        animation = resolvedAnimation_;
        return true;
    }

    if (!findAnimationAtOrBefore(file, header, address, animation) ||
        compareAnimationKey(animation, address) != 0)
        return false;
    resolvedAddress_ = address;
    resolvedAnimation_ = animation;
    hasResolvedAnimation_ = true;
    return true;
}

bool BundleReader::findAnimationAtOrBefore(SdBaseFile &file,
                                           const PackHeader &header,
                                           const AssetData::AssetFrameAddress &address,
                                           AssetData::AnimationRecord &animation) const
{
    bool found = false;
    uint32_t low = 0;
    uint32_t high = header.animationCount;
    while (low < high)
    {
        const uint32_t middle = low + (high - low) / 2;
        AssetData::AnimationRecord candidate;
        if (!readAnimation(file, header, middle, candidate))
            return false;
        const int comparison = compareAnimationKey(candidate, address);
        if (comparison > 0)
        {
            high = middle;
            continue;
        }
        animation = candidate;
        if (comparison == 0)
            return true;
        found = true;
        low = middle + 1;
    }
    return found;
}

bool BundleReader::readAnimation(SdBaseFile &file,
                                 const PackHeader &header,
                                 uint32_t index,
                                 AssetData::AnimationRecord &animation) const
{
    if (index >= header.animationCount)
        return false;
    uint8_t data[AssetData::kAnimationRecordSize];
    const uint32_t offset = AssetData::kHeaderSize + index * AssetData::kAnimationRecordSize;
    if (!readSdAt(file, offset, data, sizeof(data)))
        return false;

    animation.animationId = readU16(data);
    animation.outfitSlot = data[2];
    animation.versionIndex = data[3];
    animation.firstFrame = readU32(data + 4);
    animation.frameCount = readU16(data + 8);
    animation.frameMs = readU16(data + 10);
    animation.layoutId = data[12];
    animation.fullScreen = header.version == AssetData::kFullScreenVersion && (data[13] & 1U);
    const bool validOutfit =
        (header.packKind == AssetData::kPackKindShared && animation.outfitSlot == 0) ||
        (header.packKind == AssetData::kPackKindSpecies && animation.outfitSlot > 0);
    return animation.animationId > 0 &&
           animation.animationId <= AssetData::kMaxRuntimeAnimationId &&
           validOutfit &&
           animation.versionIndex < AssetData::kMaxVersions &&
           animation.frameCount > 0 &&
           animation.frameCount <= (header.packKind == AssetData::kPackKindShared
                                        ? AssetData::kMaxSharedFramesPerAnimation
                                        : AssetData::kMaxFramesPerAnimation) &&
           animation.frameMs > 0 && animation.frameMs <= 60000 &&
           animation.firstFrame <= header.frameCount &&
           animation.frameCount <= header.frameCount - animation.firstFrame;
}

bool BundleReader::readDescriptor(SdBaseFile &file,
                                  const PackHeader &header,
                                  uint32_t index,
                                  AssetData::FrameDescriptor &descriptor) const
{
    if (index >= header.frameCount)
        return false;
    uint8_t data[AssetData::kFrameRecordSize];
    const uint32_t offset = header.frameTableOffset + index * AssetData::kFrameRecordSize;
    if (!readSdAt(file, offset, data, sizeof(data)))
    {
        return false;
    }

    descriptor.codec = data[0];
    descriptor.width = readU16(data + 2);
    descriptor.height = readU16(data + 4);
    descriptor.payloadOffset = readU32(data + 8);
    descriptor.encodedSize = readU32(data + 12);
    descriptor.decodedSize = readU32(data + 16);
    const bool validDimensions = AssetData::validFrameDimensions(descriptor.width, descriptor.height);
    const uint32_t expectedDecodedSize = static_cast<uint32_t>(descriptor.width) *
                                         static_cast<uint32_t>(descriptor.height) * 2UL;
    return validDimensions &&
           (descriptor.codec == AssetData::kCodecPal8RunLiteral ||
            descriptor.codec == AssetData::kCodecRgb565RunLiteral) &&
           expectedDecodedSize <= AssetData::kMaxDecodedBytes &&
           descriptor.decodedSize == expectedDecodedSize &&
           descriptor.encodedSize > 0 &&
           descriptor.payloadOffset >= header.payloadOffset &&
           descriptor.payloadOffset <= header.fileSize &&
           descriptor.encodedSize <= header.fileSize - descriptor.payloadOffset;
}

bool BundleReader::recordError(AssetData::BundleError error, uint8_t speciesSlot)
{
    if (firstError_ != AssetData::BundleError::None)
        return false;

    firstError_ = error;
#if ENABLE_DEBUG
    debugFirstErrorAddress_ = debugAttemptAddress_;
#endif
    const char *resource = "asset data";
    if (error == AssetData::BundleError::NotConfigured)
        resource = "asset bundle";
    else if (error == AssetData::BundleError::InvalidAddress)
        resource = "asset reference";
    else if (speciesSlot == 0)
        resource = "shared.data";
    else
        resource = "species.data";
    copyResourceName(firstErrorResource_, sizeof(firstErrorResource_), resource);
    return false;
}
