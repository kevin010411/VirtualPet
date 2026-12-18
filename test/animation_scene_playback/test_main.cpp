#include "resources/AssetResources.h"
#include <assert.h>
#include <string.h>

#include <fstream>
#include <iterator>
#include <vector>

#include "animation/AnimationController.h"
#include "controller/CommandController.h"
#include "pet/PetBehaviorTypes.h"
#include "pet/Pet.h"
#include "../host_runtime_contract.h"
#include "display/Renderer.h"
#include "display/LayoutRenderer.h"

namespace
{
enum class RenderEventChannel : uint8_t
{
    SdRead,
    TftDraw,
};

enum class RenderEventKind : uint8_t
{
    AnimationRecord,
    LayoutMetadata,
    LayoutFrame,
    AnimationFrame,
};

struct RenderEvent
{
    RenderEventChannel channel;
    RenderEventKind kind;
    uint16_t animationId;
    uint8_t version;
    uint16_t frame;
};

std::vector<RenderEvent> events;

void recordEvent(RenderEventChannel channel, RenderEventKind kind,
                 uint16_t animationId, uint8_t version, uint16_t frame)
{
    events.push_back({channel, kind, animationId, version, frame});
}
constexpr uint16_t statusAnimationId = 14;
constexpr uint16_t statusFrameCount = 3;
constexpr unsigned long statusFrameMs = 167;
uint16_t selectedAnimationId = 0;
uint16_t selectedFrame = 0;
uint16_t selectedFrameCount = 0;
uint8_t selectedVersion = 0;
uint8_t selectedLayoutId = 0;
bool selectedFullScreen = false;
bool selectedPlayOnce = false;
uint8_t fixtureLayoutIds[2] = {};

AssetData::AnimationRef animation(uint16_t id) { return {1, 1, id}; }

std::vector<uint8_t> readFixture(const char *path)
{
    std::ifstream input(path, std::ios::binary);
    assert(input);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(input),
                                std::istreambuf_iterator<char>());
}

uint32_t readFixtureU32(const std::vector<uint8_t> &fixture, size_t offset)
{
    assert(offset + 4 <= fixture.size());
    return static_cast<uint32_t>(fixture[offset]) |
           (static_cast<uint32_t>(fixture[offset + 1]) << 8U) |
           (static_cast<uint32_t>(fixture[offset + 2]) << 16U) |
           (static_cast<uint32_t>(fixture[offset + 3]) << 24U);
}

AssetData::RuntimeManifest fixtureManifest(const std::vector<uint8_t> &fixture)
{
    AssetData::RuntimeManifest manifest = {};
    const uint8_t bundleId[16] = {
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x46, 0x77,
        0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    for (uint8_t index = 0; index < sizeof(bundleId); ++index)
        manifest.bundleId.bytes[index] = bundleId[index];
    manifest.fileSize = static_cast<uint32_t>(fixture.size());
    manifest.schemaFingerprint = readFixtureU32(fixture, 44);
    manifest.fileCrc32 = readFixtureU32(fixture, 48);
    return manifest;
}


void prepareAndTick(AnimationController &animations, LayoutRenderer &layout,
                    Renderer &renderer,
                    unsigned long now)
{
    animations.preparePlayback(now);
    assert(layout.syncPlayback(PetStatSnapshot{}));
    animations.tick(now);
}

void assertAtomicSceneBeforeFrame(uint8_t layoutVersion, uint16_t centerId)
{
    assert(events.size() == 21);
    assert(events[0].channel == RenderEventChannel::SdRead);
    assert(events[0].kind == RenderEventKind::AnimationRecord);
    for (size_t index = 0; index < 9; ++index)
    {
        const size_t readIndex = 1 + index * 2;
        const size_t drawIndex = readIndex + 1;
        assert(events[readIndex].channel == RenderEventChannel::SdRead);
        assert(events[readIndex].kind == RenderEventKind::LayoutFrame);
        assert(events[drawIndex].channel == RenderEventChannel::TftDraw);
        assert(events[drawIndex].kind == RenderEventKind::LayoutFrame);
        assert(events[drawIndex].version == layoutVersion);
        assert(events[drawIndex].frame == (index == 0 ? 1 : index + 2));
    }
    assert(events[19].channel == RenderEventChannel::SdRead);
    assert(events[19].kind == RenderEventKind::AnimationFrame);
    assert(events[20].channel == RenderEventChannel::TftDraw);
    assert(events[20].kind == RenderEventKind::AnimationFrame);
    assert(events[20].animationId == centerId);
}
} // namespace

namespace AssetData
{
bool sameBundleId(const BundleId &left, const BundleId &right)
{
    for (uint8_t index = 0; index < sizeof(left.bytes); ++index)
        if (left.bytes[index] != right.bytes[index])
            return false;
    return true;
}

bool animationReferenceExists(BundleReader &, const AnimationRef &, uint8_t, AnimationRecord *record)
{
    if (record) { record->frameCount = 1; record->frameMs = 600; }
    return true;
}
} // namespace AssetData

AssetResources::AssetResources(SdFat *sd)
    : sd_(sd), reader_(sd) {}

Renderer::Renderer(Adafruit_ST7735 *display, AssetResources &resourceRef, SPIClass *pixelSpi)
    : tft(display), resources(resourceRef), pixelSpi(pixelSpi), state(nullptr) {}
Renderer::~Renderer() = default;
void Renderer::setAnimationArea(uint8_t, uint8_t, uint8_t, uint8_t) {}
void AssetResources::recordAssetDataErrorResource(const char *) {}
bool Renderer::setAnimation(
    const AssetData::AnimationRef &reference, uint8_t versionIndex, bool playOnce, unsigned long *intervalMs)
{
    if (intervalMs) *intervalMs = resources.frameIntervalFor(reference, versionIndex, *intervalMs);
    recordEvent(RenderEventChannel::SdRead, RenderEventKind::AnimationRecord,
                reference.animationId, versionIndex, 0);
    selectedAnimationId = reference.animationId;
    selectedFrame = 0;
    selectedFrameCount = resources.frameCountFor(reference, versionIndex);
    selectedVersion = versionIndex;
    selectedLayoutId = fixtureLayoutIds[versionIndex < 2 ? versionIndex : 0];
    selectedPlayOnce = playOnce;
    return true;
}
bool Renderer::currentLayoutId(uint8_t &layoutId, bool *fullScreen) const
{
    layoutId = selectedLayoutId;
    if (fullScreen)
        *fullScreen = selectedFullScreen;
    return true;
}
AssetData::BundleError AssetResources::firstAssetDataError() const
{
    return AssetData::BundleError::None;
}
bool Renderer::advanceAnimationFrame()
{
    if (selectedFrame == selectedFrameCount)
    {
        if (selectedPlayOnce) return true;
        selectedFrame = 0;
    }
    ++selectedFrame;
    recordEvent(RenderEventChannel::SdRead, RenderEventKind::AnimationFrame,
                selectedAnimationId, selectedVersion, selectedFrame);
    recordEvent(RenderEventChannel::TftDraw, RenderEventKind::AnimationFrame,
                selectedAnimationId, selectedVersion, selectedFrame);
    return false;
}
static int failLayoutFrame = -1;
bool Renderer::ShowAnimationFrame(
    const AssetData::AnimationRef &reference, uint8_t versionIndex,
    uint16_t frameIndex, int, int, int, uint16_t, uint16_t)
{
    recordEvent(RenderEventChannel::SdRead, RenderEventKind::LayoutFrame,
                reference.animationId, versionIndex, frameIndex);
    if (frameIndex == failLayoutFrame) return false;
    recordEvent(RenderEventChannel::TftDraw, RenderEventKind::LayoutFrame,
                reference.animationId, versionIndex, frameIndex);
    return true;
}
bool Renderer::willRestartAnimationLoop() const { return false; }
bool Renderer::animationFrameFailed() const { return false; }
uint16_t AssetResources::frameCountFor(const AssetData::AnimationRef &reference, uint8_t)
{
    return reference.animationId == statusAnimationId ? statusFrameCount : 1;
}
uint16_t AssetResources::versionCountFor(const AssetData::AnimationRef &) { return 1; }
unsigned long AssetResources::frameIntervalFor(
    const AssetData::AnimationRef &reference, uint8_t, unsigned long)
{
    return reference.animationId == statusAnimationId ? statusFrameMs : 1;
}

void testAppearanceRedraw()
{
    RuntimeContract config = {};
    config.layout.layoutUnselected = {0, 0, 10};
    config.layout.layoutSelected = {0, 0, 11};
    config.layout.screenBlockCount = 3;
    config.layout.screenBlocks[0] = {ScreenBlockKind::Animation, 0, 0, 20, 128, 96};
    config.layout.screenBlocks[1] = {ScreenBlockKind::Button, 1, 0, 0, 16, 16};
    config.layout.screenBlocks[2] = {ScreenBlockKind::Stat, 16, 16, 0, 16, 16, 0, 2, 5};
    config.layout.screenRules[0] = {0, 0, 5};
    config.layout.screenRules[1] = {1, 100, 6};
    config.layout.screenRuleCount = 2;
    config.behavior.statCount = 1;
    config.buttons.buttons[0].active = true;
    config.buttons.buttons[0].kind = PetBehaviorButtonKind::UserAction;
    AssetResources resources(nullptr);
    Renderer renderer(nullptr, resources);
    CommandController commands;
    LayoutRenderer layout(renderer, resources, commands);
    commands.configure(config.buttons, config.layout);
    layout.configureRuntimeContract(config.layout, config.behavior, config.table.assetManifest.bundleId);
    selectedLayoutId = 0;
    assert(layout.syncPlayback(PetStatSnapshot{}));

    // Reloading the same bundle for another species keeps buttons and values.
    events.clear();
    config.activeSpeciesSlot = 2;
    layout.configureRuntimeContract(config.layout, config.behavior, config.table.assetManifest.bundleId);
    assert(layout.syncPlayback(PetStatSnapshot{}));
    assert(events.empty());

    // A changed stat redraws its rectangle only, without touching buttons.
    PetStatSnapshot snapshot = {};
    snapshot.customStats[0] = 1;
    assert(layout.syncPlayback(snapshot));
    assert(events.size() == 2 && events[1].frame == 6);
    events.clear();
    layout.configureRuntimeContract(config.layout, config.behavior, config.table.assetManifest.bundleId);
    assert(layout.syncPlayback(snapshot));
    assert(events.empty());

    // A different composed layout redraws before the next central frame.
    selectedLayoutId = 1;
    assert(layout.syncPlayback(snapshot));
    assert(events.size() == 6);
    events.clear();

    // The same layout ID in another bundle must not reuse old pixels.
    config.table.assetManifest.bundleId.bytes[0] = 1;
    layout.configureRuntimeContract(config.layout, config.behavior, config.table.assetManifest.bundleId);
    assert(layout.syncPlayback(snapshot));
    assert(events.size() == 6);
    events.clear();
    layout.begin();
    assert(layout.syncPlayback(snapshot));
    assert(events.size() == 6);

    events.clear();
    selectedFullScreen = true;
    assert(layout.syncPlayback(snapshot));
    snapshot.customStats[0] = 0;
    assert(layout.syncPlayback(snapshot));
    layout.drawSelection();
    layout.drawAll();
    assert(events.empty());
    selectedFullScreen = false;
    assert(layout.syncPlayback(snapshot));
    assert(events.size() == 6);
    assert(events[1].frame == 1 && events[3].frame == 3 && events[5].frame == 5);

    // Compact ranges preserve the full unsigned Pet Stat domain.
    snapshot.customStats[0] = 1;
    layout.updateValues(snapshot);
    config.layout.screenRules[0] = {0, UINT32_MAX - 1, 5};
    config.layout.screenRules[1] = {UINT32_MAX, UINT32_MAX, 6};
    snapshot.customStats[0] = UINT32_MAX - 1;
    events.clear();
    layout.updateValues(snapshot);
    assert(events.size() == 2 && events.back().frame == 5);
    snapshot.customStats[0] = UINT32_MAX;
    events.clear();
    layout.updateValues(snapshot);
    assert(events.size() == 2 && events.back().frame == 6);
    events.clear();
    layout.updateValues(snapshot);
    assert(events.empty());
}

void testPreparedFrameLifecycle()
{
    RuntimeContract config = {};
    config.playback.systemAnimations[static_cast<uint8_t>(FirmwarePlaybackRole::Battery)] = animation(3);
    AssetResources resources(nullptr);
    Renderer renderer(nullptr, resources);
    AnimationController animations(renderer, resources);
    animations.configureRuntimeContract(config.playback);
    animations.setup(animation(1));

    events.clear();
    animations.preparePlayback(1000);
    assert(events.size() == 1 && events[0].kind == RenderEventKind::AnimationRecord);
    animations.preparePlayback(2000); // Preparing twice must not advance the scene.
    assert(events.size() == 1);
    animations.tick(1000);
    assert(events.size() == 3 && events.back().kind == RenderEventKind::AnimationFrame);

    events.clear();
    animations.preparePlayback(1000);
    animations.tick(1000); // Neither the target nor frame interval changed.
    assert(events.empty());
    animations.preparePlayback(1001);
    assert(events.empty()); // Advancing pixels belongs to tick, after layout sync.
    animations.tick(1001);
    assert(events.size() == 2 && events.back().animationId == 1);

    events.clear();
    animations.preparePlayback(1001);
    animations.setBaseAnimation(animation(2));
    animations.tick(1001);
    assert(events.size() == 3 && events.back().animationId == 2);

    Animation fixed(animation(4), 1000, false, 1);
    animations.preparePlayback(1001);
    assert(animations.replace({&fixed, 1}) == PlaybackResult::Accepted);
    events.clear();
    animations.preparePlayback(1001);
    assert(events.size() == 1 && events[0].animationId == 4);
    animations.cancelAll(); // A prepared but cancelled frame must never appear.
    events.clear();
    animations.tick(1001);
    assert(events.size() == 3 && events.back().animationId == 2);

    animations.preparePlayback(1001);
    animations.requestFullRedraw();
    events.clear();
    animations.tick(1001);
    assert(events.size() == 3 && events.back().animationId == 2);

    assert(animations.replace({&fixed, 1}) == PlaybackResult::Accepted);
    events.clear();
    animations.preparePlayback(1001);
    animations.tick(1001);
    assert(events.size() == 3 && events.back().animationId == 4 && events.back().frame == 1);
    events.clear();
    animations.preparePlayback(1002);
    animations.tick(1002); // A held fixed frame is not transferred every interval.
    assert(events.empty());

    animations.requestFullRedraw(true);
    events.clear();
    animations.tick(1003);
    assert(events.size() == 2 && events.back().animationId == 4 && events.back().frame == 1);

    animations.startBatteryAnimation();
    events.clear();
    animations.tick(1002);
    assert(events.size() == 2 && events.back().animationId == 3);
}

void testCompleteStatusWaitsForFrames()
{
    AssetResources resources(nullptr);
    Renderer renderer(nullptr, resources);
    AnimationController animations(renderer, resources);
    const auto idle = animation(1);
    animations.setup(idle);
    Animation status = Animation::complete(animation(statusAnimationId), 1, FirmwarePlaybackRole::Status);
    assert(animations.replace({&status, 1}) == PlaybackResult::Accepted);

    unsigned long now = 1000;
    for (uint16_t frame = 1; frame <= statusFrameCount; ++frame)
    {
        events.clear();
        assert(animations.tick(now).result == PlaybackResult::Accepted);
        assert(!events.empty() && events.back().channel == RenderEventChannel::TftDraw);
        assert(events.back().animationId == statusAnimationId && events.back().frame == frame);
        assert(animations.hasFinitePlayback());
        if (frame < statusFrameCount) now += 4000;
    }
    animations.tick(now + statusFrameMs - 1);
    assert(animations.hasFinitePlayback());
    animations.tick(now + statusFrameMs);
    assert(!animations.hasFinitePlayback());

    status.durationMs = 200;
    assert(animations.replace({&status, 1}) == PlaybackResult::Accepted);
    animations.tick(10000);
    assert(animations.hasFinitePlayback());
    // The renderer rewinds one deferred frame. Repaint without ending a timed action.
    --selectedFrame;
    animations.requestFullRedraw(true);
    events.clear();
    animations.tick(10001);
    assert(animations.hasFinitePlayback());
    assert(events.size() == 2 && events.back().animationId == statusAnimationId && events.back().frame == 1);
    animations.tick(10200);
    assert(!animations.hasFinitePlayback());
    assert(events.back().animationId == idle.animationId);
}

int main(int argc, char **argv)
{
    testPreparedFrameLifecycle();
    testCompleteStatusWaitsForFrames();
    if (argc == 2 && strcmp(argv[1], "--appearance-redraw") == 0)
    {
        testAppearanceRedraw();
        return 0;
    }
    assert(argc == 3);
    const std::vector<uint8_t> runtimeFixture = readFixture(argv[1]);
    SdFat sd(argv[2]);
    RuntimeContract config = {};

    BundleReader reader(&sd);
    const auto manifest = fixtureManifest(runtimeFixture);
    assert(reader.configureBundle(manifest.bundleId));
    assert(loadFixtureRecords(sd, manifest, 1, 1, config));
    assert(config.layout.layoutUnselected.shared() && config.layout.layoutUnselected.valid());
    assert(config.layout.layoutSelected.shared() && config.layout.layoutSelected.valid());
    for (uint8_t version = 0; version < 2; ++version)
    {
        AssetData::AnimationRecord record;
        assert(reader.resolveAnimation({1, 1, 1, version, 0}, record));
        fixtureLayoutIds[version] = record.layoutId;
    }
    assert(fixtureLayoutIds[0] == 0 && fixtureLayoutIds[1] == 1);
    config.buttons.buttons[1] = config.buttons.buttons[0];

    AssetResources resources(nullptr);

    Renderer renderer(nullptr, resources);
    CommandController commands;
    AnimationController animations(renderer, resources);
    LayoutRenderer layout(renderer, resources, commands);
    commands.configure(config.buttons, config.layout);
    animations.configureRuntimeContract(config.playback);
    layout.configureRuntimeContract(config.layout, config.behavior, config.table.assetManifest.bundleId);
    const AssetData::AnimationRef center = animation(1);
    animations.setup(center);
    layout.begin();

    Animation first = Animation::complete(center);
    first.versionIndex = 0;
    events.clear();
    assert(animations.replace({&first, 1}) == PlaybackResult::Accepted);
    prepareAndTick(animations, layout, renderer, 1000);
    assertAtomicSceneBeforeFrame(0, center.animationId);

    // A same-layout animation reads its record and frame without layout rereads/redraws.
    events.clear();
    assert(animations.replace({&first, 1}) == PlaybackResult::Accepted);
    prepareAndTick(animations, layout, renderer, 1001);
    assert(events.size() == 3);
    assert(events[0].channel == RenderEventChannel::SdRead);
    assert(events[0].kind == RenderEventKind::AnimationRecord);
    assert(events[1].channel == RenderEventChannel::SdRead);
    assert(events[1].kind == RenderEventKind::AnimationFrame);
    assert(events[2].channel == RenderEventChannel::TftDraw);
    assert(events[2].kind == RenderEventKind::AnimationFrame);

    Animation second = Animation::complete(center);
    second.versionIndex = 1;
    events.clear();
    assert(animations.replace({&second, 1}) == PlaybackResult::Accepted);
    prepareAndTick(animations, layout, renderer, 1002);
    assertAtomicSceneBeforeFrame(1, center.animationId);

    // A display wake redraws all layout frames; SD reads and TFT draws are distinct.
    events.clear();
    layout.drawAll();
    assert(events.size() == 18);
    for (size_t index = 0; index < 9; ++index)
    {
        const size_t readIndex = index * 2;
        const size_t drawIndex = readIndex + 1;
        assert(events[readIndex].channel == RenderEventChannel::SdRead);
        assert(events[readIndex].kind == RenderEventKind::LayoutFrame);
        assert(events[drawIndex].channel == RenderEventChannel::TftDraw);
        assert(events[drawIndex].kind == RenderEventKind::LayoutFrame);
        assert(events[drawIndex].frame == (index == 0 ? 1 : index + 2));
    }

    // Selection redraws only the previous and current visible buttons.
    events.clear();
    commands.next();
    layout.drawSelection();
    assert(events.size() == 4);
    assert(events[0].channel == RenderEventChannel::SdRead);
    assert(events[0].kind == RenderEventKind::LayoutFrame);
    assert(events[1].channel == RenderEventChannel::TftDraw);
    assert(events[1].kind == RenderEventKind::LayoutFrame);
    assert(events[1].frame == 3);
    assert(events[2].channel == RenderEventChannel::SdRead);
    assert(events[2].kind == RenderEventKind::LayoutFrame);
    assert(events[3].channel == RenderEventChannel::TftDraw);
    assert(events[3].kind == RenderEventKind::LayoutFrame);
    assert(events[3].frame == 4);

    // Never paint a second highlight when erasing the previous one failed.
    events.clear();
    failLayoutFrame = 3;
    assert(!layout.drawSelection());
    assert(events.size() == 1);
    events.clear();
    failLayoutFrame = 4;
    assert(!layout.drawSelection());
    assert(events.size() == 3);
    failLayoutFrame = -1;
    assert(layout.drawSelection());

    // Appearance changes redraw before the next frame without pre-scanning products.
    events.clear();
    layout.begin();
    assert(layout.updatePlayback(1));
    assert(events.size() == 18);
    for (size_t index = 0; index < 9; ++index)
    {
        const size_t readIndex = index * 2;
        const size_t drawIndex = readIndex + 1;
        assert(events[readIndex].channel == RenderEventChannel::SdRead);
        assert(events[readIndex].kind == RenderEventKind::LayoutFrame);
        assert(events[drawIndex].channel == RenderEventChannel::TftDraw);
        assert(events[drawIndex].kind == RenderEventKind::LayoutFrame);
    }
    return 0;
}
