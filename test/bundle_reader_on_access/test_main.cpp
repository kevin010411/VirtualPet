#include "resources/AssetResources.h"
#include "display/FrameDecoder.h"
#if defined(STM32F103xB)
#include "display/Renderer.h"
#endif
#include "../../src/display/DisplayRecovery.h"
#include "SPI.h"

#include <assert.h>
#include <fstream>
#include <iterator>
#include <string>
#include <string.h>
#include <vector>

namespace
{
void writeU16(std::vector<uint8_t> &bytes, size_t offset, uint16_t value)
{
    bytes[offset] = static_cast<uint8_t>(value);
    bytes[offset + 1] = static_cast<uint8_t>(value >> 8);
}

void writeU32(std::vector<uint8_t> &bytes, size_t offset, uint32_t value)
{
    for (size_t index = 0; index < 4; ++index)
        bytes[offset + index] = static_cast<uint8_t>(value >> (index * 8));
}

std::vector<uint8_t> packForPayload(const AssetData::BundleId &bundleId,
                                    uint8_t codec, const std::vector<uint8_t> &payload,
                                    uint16_t width, uint16_t height, uint16_t versionCount = 1,
                                    bool invalidNeighbors = false)
{
    const uint16_t groups = invalidNeighbors ? 3 : 1;
    constexpr uint32_t scope = AssetData::kFrameVolumeHeaderSize;
    constexpr uint32_t groupBase = scope + 8;
    const uint32_t versionBase = groupBase + groups * 6;
    const uint32_t descriptorBase = versionBase + groups * versionCount * 12;
    const uint32_t pixelBase = descriptorBase + groups * 12;
    std::vector<uint8_t> bytes(pixelBase + payload.size(), 0);
    memcpy(bytes.data(), "VPFRAME4", 8);
    memcpy(bytes.data() + 8, bundleId.bytes, sizeof(bundleId.bytes));
    writeU32(bytes, 24, bytes.size());
    writeU16(bytes, 30, 1);
    writeU32(bytes, 32, pixelBase);
    writeU32(bytes, 36, 0xDEADBEEF); // Runtime reads the selected frame without a whole-volume CRC scan.
    writeU32(bytes, scope, groupBase);
    writeU16(bytes, scope + 4, 1);
    writeU16(bytes, scope + 6, groups);
    for (uint16_t group = 0; group < groups; ++group)
    {
        const uint32_t version = versionBase + group * versionCount * 12;
        writeU32(bytes, groupBase + group * 6, version);
        writeU16(bytes, groupBase + group * 6 + 4, versionCount);
        const uint32_t descriptor = descriptorBase + group * 12;
        for (uint16_t i = 0; i < versionCount; ++i)
        {
            writeU32(bytes, version + i * 12, descriptor);
            writeU16(bytes, version + i * 12 + 4, 1);
            writeU16(bytes, version + i * 12 + 6, invalidNeighbors && group == 2 ? 0 : 167);
        }
        writeU32(bytes, descriptor, pixelBase);
        bytes[descriptor + 6] = width;
        bytes[descriptor + 7] = height;
        writeU16(bytes, descriptor + 8, payload.size());
        writeU16(bytes, descriptor + 10, invalidNeighbors && group == 0 ? 99 : codec);
    }
    memcpy(bytes.data() + pixelBase, payload.data(), payload.size());
    return bytes;
}

bool decodePayload(const AssetData::BundleId &bundleId,
                   uint8_t codec,
                   const std::vector<uint8_t> &payload,
                   SPIClass *pixelSpi = nullptr,
                   uint16_t width = 32, uint16_t height = 32, bool *failed = nullptr)
{
    const std::vector<uint8_t> bytes = packForPayload(bundleId, codec, payload, width, height);
    SdFat sd(bytes.data(), bytes.size());

    BundleReader reader(&sd);
    if (!reader.configureBundle(bundleId))
        return false;
    uint8_t readBuffer[FrameDecoder::kDataReadBufferBytes] = {};
    uint16_t lineBuffer[FrameDecoder::kLineBufferPixels] = {};
    Adafruit_ST7735 display;
    AssetData::AssetFrameAddress address{0, 0, 1, 0, 0};
#if defined(STM32F103xB)
    SPIClass localSpi;
    if (pixelSpi == nullptr)
        pixelSpi = &localSpi;
#endif
    const bool decoded = FrameDecoder::showDataFrame(
        reader, address, &display, readBuffer, sizeof(readBuffer),
        lineBuffer, width * size_t{12}, 0, 0, 12, width, height, pixelSpi, nullptr, nullptr, failed);
    assert(!sd.isDedicatedSpi());
    return decoded;
}

void assertVersionCount(AssetResources &resources, const AssetData::AnimationRef &ref,
                        uint16_t expected)
{
    BundleReaderHostSd::openCalls = 0;
    BundleReaderHostSd::readCalls = 0;
    assert(resources.versionCountFor(ref) == expected);
    assert(BundleReaderHostSd::openCalls == 1);
    // Root header, scope and group. A missing scope can return after the first read.
    assert(BundleReaderHostSd::readCalls <= 3);
    assert(BundleReaderHostSd::liveHandles == 0);
}

void testMaximumVersion(const AssetData::BundleId &bundleId, const std::vector<uint8_t> &payload)
{
    const auto bytes = packForPayload(bundleId, AssetData::kCodecRgb565RunLiteral,
                                      payload, 32, 32, AssetData::kMaxVersions);
    SdFat sd(bytes.data(), bytes.size());
    AssetResources resources(&sd);
    assert(resources.configureBundle(bundleId));
    const AssetData::AnimationRef ref{0, 0, 1};
    assertVersionCount(resources, ref, 256);
    assert(resources.frameCountFor(ref, 255) == 1);
    assertVersionCount(resources, {0, 0, 2}, 0);
    assert(resources.firstAssetDataError() == AssetData::BundleError::None);
}

void testAssetDirectoryReuse(const AssetData::BundleId &id, const std::vector<uint8_t> &payload)
{
    using namespace BundleReaderHostSd;
    auto bytes = packForPayload(id, AssetData::kCodecRgb565RunLiteral, payload, 32, 32);
    SdFat sd(bytes.data(), bytes.size());
    const auto initialOpens = directoryOpens;
    const auto initialHandles = liveDirectories;
    {
        BundleReader reader(&sd);
        AssetData::OpenFrame frame;
        const AssetData::AssetFrameAddress address{0, 0, 1, 0, 0};
        assert(reader.configureBundle(id));
        assert(reader.openFrame(address, frame));
        frame.file.close();
        assert(reader.openFrame(address, frame));
        frame.file.close();
        assert(directoryOpens == initialOpens + 1);

        // A failed relative lookup uses the original absolute path.
        failRelativeOpen = true;
        assert(reader.openFrame(address, frame));
        frame.file.close();
        failRelativeOpen = false;
        assert(liveDirectories == initialHandles);
        assert(lastOpenPath == "/assets/frames0.data");

        assert(reader.openFrame(address, frame));
        frame.file.close();
        assert(reader.configureBundle(id));
        assert(liveDirectories == initialHandles);
        assert(reader.openFrame(address, frame));
        frame.file.close();
    }
    assert(liveDirectories == initialHandles);
    assert(liveHandles == 0);

    BundleReader reader(&sd);
    AssetData::OpenFrame frame;
    const AssetData::AssetFrameAddress address{0, 0, 1, 0, 0};
    assert(reader.configureBundle(id));
    assert(reader.openFrame(address, frame));
    frame.file.close();
    bytes[0] = 0;
    assert(!reader.openFrame(address, frame));
    assert(reader.firstError() == AssetData::BundleError::InvalidPack);
    assert(liveDirectories == initialHandles);
    assert(liveHandles == 0);
}

void testPixelVolume(const AssetData::BundleId &id, const std::vector<uint8_t> &payload)
{
    auto index = packForPayload(id, AssetData::kCodecRgb565RunLiteral, payload, 32, 32);
    const size_t pixels = index.size() - payload.size();
    const size_t descriptor = pixels - 12;
    index.resize(pixels);
    writeU32(index, 24, pixels);
    writeU32(index, descriptor, AssetData::kFrameVolumeHeaderSize);
    writeU16(index, descriptor + 4, 1);
    auto shard = std::vector<uint8_t>(index.begin(), index.begin() + AssetData::kFrameVolumeHeaderSize);
    shard.insert(shard.end(), payload.begin(), payload.end());
    writeU32(shard, 24, shard.size());
    writeU16(shard, 28, 1);
    writeU16(shard, 30, 0);
    writeU32(shard, 32, AssetData::kFrameVolumeHeaderSize);
    const AssetData::AssetFrameAddress address{0, 0, 1, 0, 0};
    for (int scenario = 0; scenario < 4; ++scenario)
    {
        SdFat sd(index.data(), index.size());
        auto mounted = shard;
        if (scenario == 2) mounted[8] ^= 1;
        if (scenario == 3) mounted.pop_back();
        if (scenario != 1) {
            BundleReaderHostSd::shardData = mounted.data();
            BundleReaderHostSd::shardSize = mounted.size();
        }

        BundleReader reader(&sd);
        assert(reader.configureBundle(id));
        AssetData::OpenFrame frame;
        assert(reader.openFrame(address, frame) == (scenario == 0));
        if (scenario == 0) {
            std::vector<uint8_t> actual(payload.size());
            assert(frame.volumeIndex == 1 && frame.file.read(actual.data(), actual.size()) == int(actual.size()));
            assert(actual == payload);
            frame.file.close();
        } else {
            assert(reader.firstError() == (scenario == 1 ? AssetData::BundleError::MissingPack : AssetData::BundleError::InvalidPack));
            assert(strcmp(reader.firstErrorResource(), "frames1.data") == 0);
        }
        assert(BundleReaderHostSd::liveHandles == 0);
    }
    for (uint32_t volume = 1; volume <= UINT16_MAX; ++volume)
    {
        writeU16(index, descriptor + 4, volume);
        SdFat sd(index.data(), index.size());
        BundleReader reader(&sd);
        assert(reader.configureBundle(id));
        AssetData::OpenFrame frame;
        assert(!reader.openFrame(address, frame));
        const std::string name = "frames" + std::to_string(volume) + ".data";
        assert(BundleReaderHostSd::lastOpenPath == "/assets/" + name);
        assert(reader.firstError() == AssetData::BundleError::MissingPack);
        assert(reader.firstErrorResource() == name);
    }
    SdFat sd(index.data(), index.size());
    BundleReader unconfigured(&sd), invalid(&sd);
    AssetData::OpenFrame frame;
    assert(!unconfigured.openFrame(address, frame));
    assert(strcmp(unconfigured.firstErrorResource(), "asset bundle") == 0);
    assert(invalid.configureBundle(id) && !invalid.openFrame({}, frame));
    assert(strcmp(invalid.firstErrorResource(), "asset reference") == 0);
}

#if defined(STM32F103xB)
void testHoldRecovery(const AssetData::BundleId &id, uint8_t height)
{
    // Two identical frames. The indexed fallback is red (0xf800).
    std::vector<uint8_t> payload;
    for (unsigned y = 0; y < height; ++y) payload.insert(payload.end(), {255, 0, 248});
    auto index = packForPayload(id, AssetData::kCodecRgb565RunLiteral, payload, 128, height);
    constexpr unsigned directory = 66;
    index.insert(index.begin() + directory, 12, 0);
    writeU32(index, 24, index.size());
    writeU32(index, 32, directory + 24);
    writeU16(index, 58, 2);
    index[63] = height == 160;
    index[64] = 1;
    writeU32(index, directory + 12, directory + 24);
    memcpy(index.data() + directory, index.data() + directory + 12, 12);
    std::vector<uint8_t> stream(29 + 384 + 128 * height);
    memcpy(stream.data(), "VP3H", 4);
    memcpy(stream.data() + 4, id.bytes, 16);
    writeU32(stream, 20, directory);
    writeU16(stream, 24, 2);
    writeU16(stream, 26, stream.size() - 28);
    stream[29] = 248;
    stream.insert(stream.end(), {1, 0, 2});
    BundleReaderHostSd::streamData = stream.data();
    BundleReaderHostSd::streamSize = stream.size();
    for (unsigned fault : {0u, 1u, 2u, 3u})
    {
        SdFat sd(index.data(), index.size());
        AssetResources resources(&sd);
        assert(resources.configureBundle(id));
        Adafruit_ST7735 display;
        SPIClass spi;
        Renderer renderer(&display, resources, &spi);
        renderer.setAnimationArea(0, 0, 128, height);
        assert(renderer.setAnimation({0, 0, 1}, 0, false));
        assert(!renderer.takeDisplayRedraw());
        if (fault == 1) BundleReaderHostSd::failStreamReadAt = 1024;
        if (fault == 2) spi.failBatch = 3;
        // Fail the stream and both indexed attempts. Next tick must
        // redraw frame zero, not silently accept its following HOLD.
        if (fault == 3) spi.failThrough = 3;
        assert(!renderer.advanceAnimationFrame());
        BundleReaderHostSd::failStreamReadAt = 0;
        if (fault == 3)
        {
            assert(spi.batches == 3 && spi.bytes.empty());
            assert(renderer.takeDisplayRedraw());
            assert(!renderer.advanceAnimationFrame());
        }
        assert(!renderer.animationFrameFailed());
        auto checkFull = [&]() {
            assert(spi.bytes.size() >= 256u * height);
            for (size_t j = spi.bytes.size() - 256u * height; j < spi.bytes.size(); j += 2)
                assert(spi.bytes[j] == 248 && spi.bytes[j + 1] == 0);
        };
        checkFull();
        assert(resources.frameReadBuffer().holdReady == (fault == 0));
        spi.bytes.clear();
        assert(!renderer.advanceAnimationFrame() && renderer.willRestartAnimationLoop());
        if (fault) checkFull();
        else assert(spi.bytes.empty());
    }
    BundleReaderHostSd::streamData = nullptr;
    BundleReaderHostSd::streamSize = 0;
}

void testCenterStream(const AssetData::BundleId &id)
{
    std::vector<uint8_t> bytes(26);
    memcpy(bytes.data(), "VPS3", 4);
    memcpy(bytes.data() + 4, id.bytes, 16);
    writeU32(bytes, 20, 64);
    writeU16(bytes, 24, 2);
    for (uint8_t color : {0x12, 0x56})
    {
        size_t start = bytes.size();
        bytes.resize(start + 2 + 384);
        bytes[start + 2] = color;
        bytes[start + 3] = 0x34;
        // Build a row from a literal and a wrapping wire-order delta,
        // then copy vertically across row, sector and DMA boundaries.
        bytes[start + 2 + 96 * 2] = 1;
        bytes.insert(bytes.end(), {192, uint8_t(color - 1), 0x34, 96, 255, 94});
        for (unsigned i = 1; i < 96; ++i)
            bytes.insert(bytes.end(), {223, 125});
        writeU16(bytes, start, bytes.size() - start - 2);
    }
    BundleReaderHostSd::streamData = bytes.data();
    BundleReaderHostSd::streamSize = bytes.size();
    SdFat sd(nullptr, 0);
    BundleReader reader(&sd);
    assert(reader.configureBundle(id));
    AssetData::FrameReadBuffer buffer;
    uint16_t lines[FrameDecoder::kLineBufferPixels];
    Adafruit_ST7735 display;
    SdBaseFile file;
    uint32_t resume = 0;
    auto draw = [&](uint16_t index, unsigned fail = 0) {
        SPIClass spi;
        spi.failBatch = fail;
        const bool ok = FrameDecoder::showStreamFrame(file, reader, 64, 2,
            {0, 0, 1, 0, index}, display, &spi, buffer, lines, 32, false, resume);
        if (fail) { assert(!ok); return; }
        assert(ok && spi.bytes.size() == 128 * 96 * 2);
        for (unsigned i = 0; i < spi.bytes.size(); i += 2)
            assert(spi.bytes[i] == (index ? 0x56 : 0x12) - (i % 256 == 0) && spi.bytes[i + 1] == 0x34);
    };
    draw(0);
    buffer.discardStreamBytes();
    draw(1);
    draw(0, 3);
    draw(0, 24);
    draw(0);
    assert(!sd.isDedicatedSpi());
    file.close();

    // Two independent full frames, each followed by one or more HOLDs.
    bytes.resize(26);
    memcpy(bytes.data(), "VP3H", 4);
    writeU16(bytes, 24, 5);
    auto appendFull = [&](uint8_t color) {
        const unsigned start = bytes.size();
        bytes.resize(start + 3 + 384 + 128 * 80);
        bytes[start + 3] = color;
        writeU16(bytes, start, bytes.size() - start - 2);
    };
    appendFull(0x12);
    const unsigned firstHold = bytes.size();
    bytes.insert(bytes.end(), {1, 0, 2, 1, 0, 2});
    appendFull(0x56);
    bytes.insert(bytes.end(), {1, 0, 2});
    BundleReaderHostSd::streamData = bytes.data();
    BundleReaderHostSd::streamSize = bytes.size();
    auto play = [&](unsigned i, unsigned fail = 0) {
        SPIClass spi;
        spi.failBatch = fail;
        display.windows.clear();
        bool ok = FrameDecoder::showStreamFrame(file, reader, 64, 5, {0, 0, 1, 0, uint16_t(i)},
            display, &spi, buffer, lines, 40, false, resume, 0, 80);
        assert(!sd.isDedicatedSpi());
        if (!ok) { assert(!buffer.holdReady); return false; }
        if (i == 0 || i == 3)
        {
            assert(display.windows.size() == 1 && display.windows[0].y == 40);
            assert(display.windows[0].w == 128 && display.windows[0].h == 80);
            assert(spi.bytes.size() == 128 * 80 * 2);
            for (unsigned j = 0; j < spi.bytes.size(); j += 2)
                assert(spi.bytes[j] == (i ? 0x56 : 0x12) && spi.bytes[j+1] == 0);
        }
        else assert(spi.bytes.empty() && display.windows.empty());
        return true;
    };
    assert(play(0) && play(1) && play(2) && play(3) && play(4));
    // A failed restart cannot reuse the preceding loop's successful image.
    for (unsigned batch : {1u, 10u, 20u})
    {
        assert(!play(0, batch) && !play(1));
        assert(play(0) && play(1));
    }
    for (unsigned pos : {26u, 512u, 1024u, 10240u})
    {
        BundleReaderHostSd::failStreamReadAt = pos;
        assert(!play(0) && !play(0));
        BundleReaderHostSd::failStreamReadAt = 0;
        assert(!play(1));
        assert(play(0) && play(1));
    }
    BundleReaderHostSd::failStreamStop = true;
    assert(!play(0) && !play(1));
    assert(play(0));
    buffer.releaseStreamBytes();
    assert(play(1));
    buffer.discardStreamBytes();
    assert(!play(2));
    assert(play(0) && play(1) && play(2) && !play(3, 10) && !play(4));
    // A failed HOLD read must not carry the previous success forward.
    assert(play(0));
    buffer.releaseStreamBytes();
    BundleReaderHostSd::failStreamReadAt = firstHold;
    assert(!play(1));
    BundleReaderHostSd::failStreamReadAt = 0;
    assert(!play(2));
    assert(play(0) && play(1));
    file.close();

    // One paired full frame. Each batch starts with a direct word, then
    // two wrapping deltas followed by a repeat covering the rest of a row.
    bytes.resize(26);
    writeU16(bytes, 24, 1);
    bytes.insert(bytes.end(), {0, 0, 1});
    const size_t palette = bytes.size();
    bytes.resize(palette + 448);
    writeU16(bytes, palette + 64, 65535);
    writeU16(bytes, palette, 2);
    writeU16(bytes, palette + 384, 1);
    for (unsigned row = 0; row < 4; ++row)
        bytes.insert(bytes.end(), {32, 0, 255, 93});
    writeU16(bytes, 26, bytes.size() - 28);
    BundleReaderHostSd::streamData = bytes.data();
    BundleReaderHostSd::streamSize = bytes.size();
    SPIClass pairSpi;
    assert(FrameDecoder::showStreamFrame(file, reader, 64, 1, {0, 0, 1, 0, 0},
        display, &pairSpi, buffer, lines, 0, false, resume, 0, 4));
    assert(pairSpi.bytes.size() == 1024);
    for (unsigned row = 0; row < 4; ++row)
    {
        const auto *data = pairSpi.bytes.data() + row * 256;
        assert(data[0] == 255 && data[1] == 255 && data[2] == 1 && data[3] == 0);
        assert(data[4] == 2 && data[5] == 0 && data[254] == 2 && data[255] == 0);
    }
    file.close();
    BundleReaderHostSd::streamData = nullptr;
    BundleReaderHostSd::streamSize = 0;
}

void testAdjacentFrames(const AssetData::BundleId &id)
{
    // The first descriptor straddles a sector; the next ten span a cache window.
    constexpr unsigned frames = 11;
    constexpr unsigned directory = 508;
    constexpr unsigned pixels = directory + frames * 12;
    constexpr unsigned frameBytes = 160 * 3;
    auto bytes = packForPayload(id, AssetData::kCodecRgb565RunLiteral, {0}, 128, 160);
    const unsigned version = AssetData::kFrameVolumeHeaderSize + 8 + 6;
    bytes.resize(pixels + frames * frameBytes);
    writeU32(bytes, 24, bytes.size());
    writeU32(bytes, 32, pixels);
    writeU32(bytes, version, directory);
    writeU16(bytes, version + 4, frames);
    for (unsigned i = 0; i < frames; ++i)
    {
        const unsigned descriptor = directory + i * 12;
        const unsigned offset = pixels + i * frameBytes;
        writeU32(bytes, descriptor, offset);
        bytes[descriptor + 6] = 128;
        bytes[descriptor + 7] = 160;
        writeU16(bytes, descriptor + 8, frameBytes);
        writeU16(bytes, descriptor + 10, AssetData::kCodecRgb565RunLiteral);
        for (unsigned row = 0; row < 160; ++row)
        {
            bytes[offset + row * 3] = 0xff;
            writeU16(bytes, offset + row * 3 + 1, i * 256 + row);
        }
    }

    SdFat sd(bytes.data(), bytes.size());
    AssetResources resources(&sd);
    assert(resources.configureBundle(id));
    auto &buffer = resources.frameReadBuffer();
    uint16_t lines[FrameDecoder::kLineBufferPixels];
    Adafruit_ST7735 display;
    auto draw = [&](unsigned frame, unsigned expected) {
        SPIClass spi;
        AssetData::AssetFrameAddress address{0, 0, 1, 0, static_cast<uint16_t>(frame)};
        assert(FrameDecoder::showDataFrame(resources.frameReader(), address, &display,
            buffer.bytes, sizeof(buffer.bytes), lines, FrameDecoder::kLineBufferPixels,
            0, 0, 12, 128, 160, &spi, nullptr, &buffer.tail));
        assert(spi.bytes.size() == 128 * 160 * 2);
        for (unsigned i = 0; i < 128 * 160; ++i)
            assert(spi.bytes[2 * i] == expected && spi.bytes[2 * i + 1] == i / 128);
    };
    for (unsigned i = 0; i < frames; ++i)
        draw(i, i);
    draw(3, 3);
    draw(1, 1);
    // The root header changes between consecutive frames. Both the next
    // descriptor and the prefetched pixels must come from the new pack.
    writeU32(bytes, 36, 0x12345678);
    writeU32(bytes, directory + 2 * 12, pixels + 5 * frameBytes);
    draw(2, 5);
    draw(0, 0);
    for (unsigned row = 0; row < 160; ++row)
        bytes[pixels + frameBytes + row * 3 + 2] = 42;
    writeU32(bytes, 36, 0x12345679);
    draw(1, 42);
}
#endif

void testWebFixture(const std::string &root)
{
    std::ifstream pack(root + "/assets/frames0.data", std::ios::binary);
    assert(pack.good());
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(pack),
                                     std::istreambuf_iterator<char>()};
    assert(bytes.size() >= AssetData::kFrameVolumeHeaderSize);
    std::ifstream metadata(root + "/animation-id.txt");
    unsigned animationId;
    assert(metadata >> animationId);
    assert(animationId < AssetData::kMaxRuntimeAnimationId);
    AssetData::BundleId bundleId;
    memcpy(bundleId.bytes, bytes.data() + 8, sizeof(bundleId.bytes));
    SdFat sd(bytes.data(), bytes.size());
    AssetResources resources(&sd);
    assert(resources.configureBundle(bundleId));
    const AssetData::AnimationRef ref{1, 1, static_cast<uint16_t>(animationId)};
    assertVersionCount(resources, ref, 28);
    assertVersionCount(resources, {1, 1, AssetData::kMaxRuntimeAnimationId}, 0);
    assertVersionCount(resources, {1, 2, ref.animationId}, 0);
    assert(resources.frameCountFor(ref, 28) == 0);
    for (const uint8_t version : {0, 13, 14, 27})
    {
        assert(resources.frameCountFor(ref, version) == 1);
        assert(resources.frameIntervalFor(ref, version, 0) == 180U + version);
        const AssetData::AssetFrameAddress address{1, 1, ref.animationId, version, 0};
        AssetData::OpenFrame frame;
        assert(resources.frameReader().openFrame(address, frame));
        assert(frame.descriptor.codec == (version % 2 ? AssetData::kCodecRgb565RunLiteral :
                                                         AssetData::kCodecPal8RunLiteral));
        assert(frame.descriptor.width == 128 && frame.descriptor.height == 96);
        frame.file.close();
        uint16_t lineBuffer[FrameDecoder::kLineBufferPixels] = {};
        Adafruit_ST7735 display;
        SPIClass pixelSpi;
        assert(FrameDecoder::showDataFrame(
            resources.frameReader(), address, &display,
            resources.readBuffer(), AssetData::kDataReadBufferBytes,
            lineBuffer, FrameDecoder::kLineBufferPixels, 0, 0, FrameDecoder::kWorkingBatchLines,
            128, 96, &pixelSpi));
        constexpr size_t pixelCount = 128 * 96;
#if defined(STM32F103xB)
        assert(pixelSpi.bytes.size() == pixelCount * 2);
#else
        assert(display.pixels.size() == pixelCount);
#endif
        for (size_t index = 0; index < pixelCount; ++index)
        {
            const uint16_t expected = version % 2 ? (index < 200 ? index + 1 : 0)
                                                 : (index % 2 ? 0x07E0 : 0xF800);
#if defined(STM32F103xB)
            const uint16_t pixel = (pixelSpi.bytes[index * 2] << 8) | pixelSpi.bytes[index * 2 + 1];
#else
            const uint16_t pixel = display.pixels[index];
#endif
            assert(pixel == expected);
        }
    }
    assert(resources.firstAssetDataError() == AssetData::BundleError::None);
}
} // namespace

int main(int argc, char **argv)
{
    AssetData::BundleId bundleId;
    for (size_t index = 0; index < sizeof(bundleId.bytes); ++index)
        bundleId.bytes[index] = static_cast<uint8_t>(index + 1);
    const std::vector<uint8_t> bytes = packForPayload(bundleId, AssetData::kCodecRgb565RunLiteral,
                                                    {0x80, 0}, 32, 32, 1, true);

    SdFat sd(bytes.data(), bytes.size());

    BundleReader reader(&sd);
    assert(reader.configureBundle(bundleId));
    AssetData::AssetFrameAddress validAddress{0, 0, 2, 0, 0};
    AssetData::OpenFrame frame;
    assert(reader.openFrame(validAddress, frame));
    assert(frame.descriptor.codec == AssetData::kCodecRgb565RunLiteral);
    frame.file.close();

    BundleReader selectedFailureReader(&sd);
    assert(selectedFailureReader.configureBundle(bundleId));
    AssetData::AssetFrameAddress invalidSelectedDescriptor{0, 0, 1, 0, 0};
    assert(!selectedFailureReader.openFrame(invalidSelectedDescriptor, frame));
    assert(selectedFailureReader.firstError() == AssetData::BundleError::InvalidFrame);
#if ENABLE_ASSET_ERROR_DETAIL
    assert(strcmp(selectedFailureReader.firstErrorName(), "invalid frame") == 0);
    const AssetData::AssetFrameAddress failedAddress = selectedFailureReader.firstErrorAddress();
    assert(failedAddress.speciesSlot == 0);
    assert(failedAddress.outfitSlot == 0);
    assert(failedAddress.animationId == 1);
    assert(failedAddress.versionIndex == 0);
    assert(failedAddress.frameIndex == 0);
#endif

    std::vector<uint8_t> validPayload;
    for (size_t packet = 0; packet < 8; ++packet)
    {
        validPayload.push_back(0xFF); // RGB565 run of 128 pixels.
        validPayload.push_back(0x34);
        validPayload.push_back(0x12);
    }
    assert(decodePayload(bundleId, AssetData::kCodecRgb565RunLiteral, validPayload));
    testMaximumVersion(bundleId, validPayload);
    testAssetDirectoryReuse(bundleId, validPayload);
#if defined(STM32F103xB)
    testAdjacentFrames(bundleId);
    // A failed middle batch or final drain must replay from pixel zero.
    for (unsigned batch : {3u, 6u})
    {
        SPIClass spi;
        spi.failBatch = batch;
        DisplayRecovery recovery;
        unsigned attempts = 0;
        assert(recovery.draw([&](bool &failed) {
            ++attempts;
            spi.bytes.clear();
            return decodePayload(bundleId, AssetData::kCodecRgb565RunLiteral,
                                 validPayload, &spi, 32, 32, &failed);
        }));
        assert(attempts == 2 && spi.bytes.size() == 2048);
        assert(!recovery.beginTick());
    }
    DisplayRecovery recovery;
    unsigned calls = 0;
    auto broken = [&](bool &failed) { ++calls; failed = true; return false; };
    assert(!recovery.draw(broken) && calls == 2); // no foreground at boot
    assert(!recovery.beginTick());
    assert(recovery.draw(broken) && calls == 4);
    assert(recovery.draw([](bool &) { assert(false); return false; })); // skip the next highlight
    assert(recovery.beginTick());
    assert(!recovery.draw(broken) && calls == 6); // no recursive redraw
    assert(!recovery.beginTick());
    assert(!recovery.draw([&](bool &failed) {
        ++calls;
        return decodePayload(bundleId, AssetData::kCodecRgb565RunLiteral,
                             {0xff, 1, 0}, nullptr, 32, 32, &failed);
    }));
    assert(calls == 7 && !recovery.beginTick());
#endif
    testPixelVolume(bundleId, validPayload);
#if defined(STM32F103xB)
    std::vector<uint8_t> fullScreenPayload;
    for (int row = 0; row < 160; ++row)
    {
        fullScreenPayload.push_back(0xFF); // One RGB565 run per row.
        fullScreenPayload.push_back(static_cast<uint8_t>(row));
        fullScreenPayload.push_back(0x12);
    }
    SPIClass pixelSpi;
    assert(decodePayload(bundleId, AssetData::kCodecRgb565RunLiteral, fullScreenPayload, &pixelSpi, 128, 160));
    auto expectedSizes = std::vector<size_t>(26, 128 * 6 * 2);
    expectedSizes.push_back(128 * 4 * 2);
    assert(pixelSpi.transferSizes == expectedSizes);
    assert(pixelSpi.bytes.size() == 128 * 160 * 2);
    for (size_t index = 0; index < pixelSpi.bytes.size(); index += 2)
    {
        assert(pixelSpi.bytes[index] == 0x12);
        assert(pixelSpi.bytes[index + 1] == index / (128 * 2));
    }
    assert(BundleReaderHostSd::streamStarts == 0 && BundleReaderHostSd::streamStops == 0);

    std::vector<uint8_t> fullScreenLiterals;
    for (uint16_t row = 0; row < 160; ++row)
    {
        fullScreenLiterals.push_back(0x7F);
        for (uint16_t column = 0; column < 128; ++column)
        {
            fullScreenLiterals.push_back(column);
            fullScreenLiterals.push_back(row);
        }
    }
    SPIClass streamedSpi;
    assert(decodePayload(bundleId, AssetData::kCodecRgb565RunLiteral,
                         fullScreenLiterals, &streamedSpi, 128, 160));
    assert(streamedSpi.bytes.size() == 128 * 160 * 2);
    for (size_t pixel = 0; pixel < 128 * 160; ++pixel)
    {
        assert(streamedSpi.bytes[pixel * 2] == pixel / 128);
        assert(streamedSpi.bytes[pixel * 2 + 1] == pixel % 128);
    }
    assert(BundleReaderHostSd::streamStarts == 1 && BundleReaderHostSd::streamStops == 1);

    BundleReaderHostSd::failStreamStop = true;
    assert(!decodePayload(bundleId, AssetData::kCodecRgb565RunLiteral,
                          fullScreenLiterals, nullptr, 128, 160));
    assert(BundleReaderHostSd::streamStarts == 2 && BundleReaderHostSd::streamStops == 3);

    fullScreenLiterals.pop_back();
    assert(!decodePayload(bundleId, AssetData::kCodecRgb565RunLiteral,
                          fullScreenLiterals, nullptr, 128, 160));
    assert(BundleReaderHostSd::streamStarts == 3 && BundleReaderHostSd::streamStops == 4);
#endif

    std::vector<uint8_t> trailingPayload = validPayload;
    trailingPayload.push_back(0);
    assert(!decodePayload(bundleId, AssetData::kCodecRgb565RunLiteral, trailingPayload));
    assert(!decodePayload(bundleId, AssetData::kCodecRgb565RunLiteral, {0xFF, 0x34}));
    assert(!decodePayload(bundleId, AssetData::kCodecPal8RunLiteral,
                          {0, 0x34, 0x12, 0xFF, 1}));

    std::vector<uint8_t> rgbLiterals;
    std::vector<uint8_t> expectedWire;
    for (uint16_t packet = 0; packet < 8; ++packet)
    {
        rgbLiterals.push_back(0x7F);
        for (uint16_t pixel = 0; pixel < 128; ++pixel)
        {
            const uint8_t low = static_cast<uint8_t>(pixel * 3 + packet);
            const uint8_t high = static_cast<uint8_t>(packet * 29 + pixel);
            rgbLiterals.push_back(low);
            rgbLiterals.push_back(high);
            expectedWire.push_back(high);
            expectedWire.push_back(low);
        }
    }
    SPIClass literalSpi;
    assert(decodePayload(bundleId, AssetData::kCodecRgb565RunLiteral, rgbLiterals, &literalSpi));
#if defined(STM32F103xB)
    assert(literalSpi.bytes == expectedWire);
    testCenterStream(bundleId);
    for (uint8_t h : {80, 96, 160}) testHoldRecovery(bundleId, h);
#endif
    rgbLiterals.pop_back();
    assert(!decodePayload(bundleId, AssetData::kCodecRgb565RunLiteral, rgbLiterals));

    std::vector<uint8_t> indexedLiterals{0, 0x34, 0x12};
    for (int packet = 0; packet < 8; ++packet)
    {
        indexedLiterals.push_back(0x7F);
        indexedLiterals.insert(indexedLiterals.end(), 128, 0);
    }
    assert(decodePayload(bundleId, AssetData::kCodecPal8RunLiteral, indexedLiterals));
    // The final packet is in a later SD read and uses a one-entry palette.
    indexedLiterals.back() = 1;
    assert(!decodePayload(bundleId, AssetData::kCodecPal8RunLiteral, indexedLiterals));
    if (argc == 2)
        testWebFixture(argv[1]);
    return 0;
}
