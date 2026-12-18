#ifndef BUNDLE_READER_ON_ACCESS_SDFAT_H
#define BUNDLE_READER_ON_ACCESS_SDFAT_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <string>

#define SD_FAT_VERSION 20301
#define ENABLE_DEDICATED_SPI 1

constexpr uint8_t FILE_READ = 0;

namespace BundleReaderHostSd
{
inline const uint8_t *mountedData = nullptr;
inline size_t mountedSize = 0;
inline size_t openCalls = 0;
inline std::string lastOpenPath;
inline size_t readCalls = 0;
inline size_t liveHandles = 0;
inline size_t directoryOpens = 0;
inline size_t liveDirectories = 0;
inline bool failRelativeOpen = false;
inline size_t streamStarts = 0;
inline size_t streamStops = 0;
inline bool failStreamStop = false;
inline const uint8_t *streamData = nullptr;
inline size_t streamSize = 0;
inline size_t failStreamReadAt = 0;
inline const uint8_t *shardData = nullptr;
inline size_t shardSize = 0;
}

class File
{
public:
    explicit operator bool() const { return isOpen(); }
    bool isOpen() const { return data_ != nullptr || directory_; }
    bool isDir() const { return directory_; }
    int read(void *destination, size_t count)
    {
        ++BundleReaderHostSd::readCalls;
        if (BundleReaderHostSd::failStreamReadAt && data_ == BundleReaderHostSd::streamData &&
            position_ == BundleReaderHostSd::failStreamReadAt)
            return -1;
        if (destination == nullptr || count > size_ - position_)
            return -1;
        uint8_t *bytes = static_cast<uint8_t *>(destination);
        for (size_t index = 0; index < count; ++index)
            bytes[index] = data_[position_ + index];
        position_ += count;
        return static_cast<int>(count);
    }
    bool seekSet(uint32_t offset)
    {
        if (offset > size_)
            return false;
        position_ = offset;
        return true;
    }
    uint32_t fileSize() const { return static_cast<uint32_t>(size_); }
    uint32_t curPosition() const { return static_cast<uint32_t>(position_); }
    bool open(const char *path, uint8_t)
    {
        close();
        if (strcmp(path, "/assets") == 0)
        {
            ++BundleReaderHostSd::directoryOpens;
            ++BundleReaderHostSd::liveDirectories;
            directory_ = true;
            return true;
        }
        ++BundleReaderHostSd::openCalls;
        BundleReaderHostSd::lastOpenPath = path;
        if (strcmp(path, "/assets/frames0.data") == 0)
        {
            data_ = BundleReaderHostSd::mountedData;
            size_ = BundleReaderHostSd::mountedSize;
        }
        else if (strcmp(path, "/assets/frames1.data") == 0)
        {
            data_ = BundleReaderHostSd::shardData;
            size_ = BundleReaderHostSd::shardSize;
        }
        else if (strcmp(path, "/assets/00000040.vps") == 0 || strcmp(path, "/assets/00000042.vps") == 0)
        {
            data_ = BundleReaderHostSd::streamData;
            size_ = BundleReaderHostSd::streamSize;
        }
        if (data_) ++BundleReaderHostSd::liveHandles;
        position_ = 0;
        return data_ != nullptr;
    }
    bool open(File *parent, const char *name, uint8_t flags)
    {
        if (!parent->isDir() || BundleReaderHostSd::failRelativeOpen)
            return false;
        const std::string path = std::string("/assets/") + name;
        return open(path.c_str(), flags);
    }
    void close()
    {
        if (data_) --BundleReaderHostSd::liveHandles;
        if (directory_) --BundleReaderHostSd::liveDirectories;
        directory_ = false;
        data_ = nullptr;
        size_ = 0;
        position_ = 0;
    }

private:
    const uint8_t *data_ = nullptr;
    size_t size_ = 0;
    size_t position_ = 0;
    bool directory_ = false;
};

class SdFat
{
public:
    SdFat(const uint8_t *data, size_t size)
    {
        BundleReaderHostSd::mountedData = data;
        BundleReaderHostSd::mountedSize = size;
        BundleReaderHostSd::shardData = nullptr;
        BundleReaderHostSd::shardSize = 0;
    }

    bool hasDedicatedSpi() const { return true; }
    bool isDedicatedSpi() const { return dedicated_; }
    bool setDedicatedSpi(bool dedicated)
    {
        if (dedicated)
        {
            ++BundleReaderHostSd::streamStarts;
        }
        else
        {
            ++BundleReaderHostSd::streamStops;
            if (BundleReaderHostSd::failStreamStop)
            {
                BundleReaderHostSd::failStreamStop = false;
                return false;
            }
        }
        dedicated_ = dedicated;
        return true;
    }

private:
    bool dedicated_ = false;
};

using SdBaseFile = File;

#endif // BUNDLE_READER_ON_ACCESS_SDFAT_H
