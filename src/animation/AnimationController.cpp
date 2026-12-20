#include "resources/AssetResources.h"
#include "common/FirmwareRandom.h"
#include "animation/AnimationController.h"

#include "display/Renderer.h"
#include "animation/RuntimePlaybackConfig.h"

namespace {
constexpr uint8_t kMaxRepeatedActionPlaybackCount = 5;
constexpr uint8_t kBaseLoopsPerSelection = 10;
} // namespace


AnimationController::AnimationController(Renderer &rendererRef, AssetResources &resourcesRef)
    : renderer(rendererRef), resources(resourcesRef) {}

void AnimationController::configureRuntimeContract(const RuntimePlaybackConfig &config) {
    runtimeContract = &config;
}

AssetData::AnimationRef AnimationController::systemAnimation(FirmwarePlaybackRole id) const {
    const size_t index = static_cast<size_t>(id);
    return runtimeContract != nullptr && index < kFirmwarePlaybackRoleCount
               ? runtimeContract->systemAnimations[index]
               : AssetData::AnimationRef{};
}

AssetData::AnimationRef AnimationController::resolvedAnimation(const Animation &animation) const {
    return animation.asset.valid() ? animation.asset : systemAnimation(animation.playbackRole);
}

#if ENABLE_SEQUENCE_AUDIO
SequenceAudioRef AnimationController::audioFor(const AssetData::AnimationRef &animation) const {
    return runtimeContract != nullptr && animation.valid()
        ? runtimeContract->animationAudio[animation.animationId - 1] : SequenceAudioRef{};
}
#endif

#if PLAY_BACKGROUND_MUSIC
void AnimationController::resumeBackground() {
    if (!dirtyAnimation && !renderer.animationFrameFailed() && showAnimation.valid() && showAnimation == base.animation)
        audioPlayer.resumeBackground(resources.sdCard());
}
#endif

void AnimationController::setup(const AssetData::AnimationRef &baseAnimation) {
    cancelAll();
#if ENABLE_SEQUENCE_AUDIO && !ENABLE_BACKGROUND_MUSIC
    baseAudio = {};
#endif
    base = {};
    remainingDisplayMs = 0;
    animateDone = true;
    frameInterval = frameIntervalSlow;
    lastFrameTime = 0;
    lastPlaybackUpdateTime = 0;
    showPlaybackRole = FirmwarePlaybackRole::None;
    showAnimation = {};
    showVersionIndex = 0;
    setBaseAnimation(baseAnimation);
    renderer.setAnimation(base.animation, base.version, false);
}

bool AnimationController::chooseBaseVersion(const AssetData::AnimationRef &animation) {
    const uint16_t count = resources.versionCountFor(animation);
    if (!count) return false;
    const uint8_t version = count == 1 ? 0 : static_cast<uint8_t>(FirmwareRandom::below(count));
    const bool changed = !(base.animation == animation) || version != base.version;
    base = {animation, version, 0};
    return changed;
}

bool AnimationController::rotateBaseAfterLoop() {
    if (!base.animation.valid() || ++base.completedLoops < kBaseLoopsPerSelection) return false;
    base.completedLoops = 0;
    return chooseBaseVersion(base.animation);
}

void AnimationController::setBaseAnimation(const AssetData::AnimationRef &baseAnimation) {
    bool changed = baseAnimation.valid() && !(baseAnimation == base.animation) && chooseBaseVersion(baseAnimation);
#if ENABLE_SEQUENCE_AUDIO && !ENABLE_BACKGROUND_MUSIC
    const auto mappedAudio = audioFor(base.animation);
    changed = changed || baseAudio.offset != mappedAudio.offset ||
        baseAudio.sampleCount != mappedAudio.sampleCount;
    baseAudio = mappedAudio;
    if (changed && synchronizedMode == SynchronizedMode::Base) {
        audioPlayer.stop();
        synchronizedMode = SynchronizedMode::None;
        timelineStarted = false;
    }
#endif
    if (changed) {
        dirtyAnimation = true;
        preparedFrame = PreparedFrame::Unprepared;
    }
}

bool AnimationController::hasAnimation(FirmwarePlaybackRole id) const { return hasAnimation(systemAnimation(id)); }

bool AnimationController::hasAnimation(const AssetData::AnimationRef &animation) const {
    return animation.valid() && resources.frameCountFor(animation) > 0;
}

bool AnimationController::hasAnimations(const FirmwarePlaybackRole *ids, size_t count) const {
    if (ids == nullptr || count == 0) return false;
    for (size_t index = 0; index < count; ++index) {
        if (!hasAnimation(ids[index])) return false;
    }
    return true;
}

PlaybackResult AnimationController::validate(const Animation &animation) const {
    if (animation.repeatCount == 0 || animation.repeatCount > kMaxRepeatedActionPlaybackCount)
        return PlaybackResult::PlaybackFailed;
    const AssetData::AnimationRef reference = resolvedAnimation(animation);
    if (!reference.valid()) return PlaybackResult::AnimationMissing;
    const uint16_t frameCount = resources.frameCountFor(reference, animation.versionIndex);
    if (frameCount == 0 || (animation.isFixedFrame() && animation.frameIndex > frameCount))
        return PlaybackResult::AnimationMissing;
    return PlaybackResult::Accepted;
}

PlaybackResult AnimationController::replace(const AnimationSequence &sequence) {
    if (sequence.items == nullptr || sequence.count == 0 || sequence.count > kMaxQueuedAnimations)
        return PlaybackResult::QueueFull;
    for (uint8_t index = 0; index < sequence.count; ++index) {
        const PlaybackResult result = validate(sequence.items[index]);
        if (result != PlaybackResult::Accepted) return result;
    }
    cancelAll();
#if ENABLE_SEQUENCE_AUDIO
    bool synchronize = sequence.loop;
    for (uint8_t index = 0; index < sequence.count; ++index)
        synchronize = synchronize || audioFor(resolvedAnimation(sequence.items[index])).bound();
    synchronizedMode = synchronize ? SynchronizedMode::Sequence : SynchronizedMode::None;
    sequenceLoops = sequence.loop;
    synchronizedSegment = 0;
    synchronizedSegmentElapsedMs = 0;
    synchronizedTargetPending = true;
    synchronizedFrame = 0;
    if (synchronizedMode == SynchronizedMode::Sequence) {
        for (uint8_t index = 0; index < sequence.count; ++index) {
            const auto &item = sequence.items[index];
            const auto reference = resolvedAnimation(item);
            const uint32_t interval = resources.frameIntervalFor(reference, item.versionIndex, frameIntervalSlow);
            synchronizedIntervalMs[index] = interval ? interval : 1;
            synchronizedPassMs[index] = item.isFixedFrame() ? item.durationMs :
                uint32_t(resources.frameCountFor(reference, item.versionIndex)) * synchronizedIntervalMs[index];
            if (synchronizedPassMs[index] == 0) synchronizedPassMs[index] = 1;
            synchronizedDurationMs[index] = (item.durationMs ? item.durationMs : synchronizedPassMs[index]) * item.repeatCount;
        }
    }
#endif
    animationQueueCount = sequence.count;
    for (uint8_t index = 0; index < sequence.count; ++index)
        animationQueue[index] = sequence.items[index];
    return PlaybackResult::Accepted;
}

void AnimationController::cancelAll() {
#if ENABLE_SEQUENCE_AUDIO
    audioPlayer.stop();
    synchronizedMode = SynchronizedMode::None;
    timelineStarted = false;
#endif
    animationQueueCount = 0;
    finishSegment();
}

void AnimationController::finishSegment() {
    hasActiveAnimation = false;
    activeRepeatsRemaining = 0;
    dirtyAnimation = true;
    animateDone = false;
    preparedFrame = PreparedFrame::Unprepared;
}

bool AnimationController::isBusy() const { return hasActiveAnimation || animationQueueCount > 0; }

bool AnimationController::hasFinitePlayback() const {
#if ENABLE_SEQUENCE_AUDIO
    if (synchronizedMode == SynchronizedMode::Sequence) return !sequenceLoops;
#endif
    return animationQueueCount > 0 || (hasActiveAnimation &&
        (activeAnimation.playOnce || activeAnimation.durationMs > 0));
}

FirmwarePlaybackRole AnimationController::currentPlaybackRole() const {
    return hasActiveAnimation ? activeAnimation.playbackRole : showPlaybackRole;
}

void AnimationController::requestFullRedraw(bool preservePlayback) {
    fullRedrawRequested = true;
    if (preservePlayback) {
        // Repaint the current visual without consuming a repeat or finishing a timed action.
        if (!dirtyAnimation && showAnimation.valid())
            preparedFrame = hasActiveAnimation && activeAnimation.isFixedFrame()
                ? PreparedFrame::FirstFrame : PreparedFrame::Advance;
#if ENABLE_SEQUENCE_AUDIO
        if (synchronizedMode != SynchronizedMode::None) preparedFrame = PreparedFrame::Advance;
#endif
        return;
    }
    dirtyAnimation = true;
    showPlaybackRole = FirmwarePlaybackRole::None;
    showAnimation = {};
    animateDone = true;
    lastFrameTime = 0;
    preparedFrame = PreparedFrame::Unprepared;
}

bool AnimationController::takeFullRedrawRequest() {
    const bool requested = fullRedrawRequested;
    fullRedrawRequested = false;
    return requested;
}

bool AnimationController::hasAnimationPending(FirmwarePlaybackRole id) const {
    if (hasActiveAnimation && activeAnimation.playbackRole == id) return true;
    for (uint8_t index = 0; index < animationQueueCount; ++index) {
        if (animationQueue[index].playbackRole == id) return true;
    }
    return false;
}

void AnimationController::updateElapsed(unsigned long elapsed) {
    if (!hasActiveAnimation || activeAnimation.playsToEnd()) return;
    if (elapsed < remainingDisplayMs && (activeAnimation.isFixedFrame() || !animateDone)) {
        remainingDisplayMs -= elapsed;
        return;
    }
    completeActiveAnimation();
}

void AnimationController::completeActiveAnimation() {
    if (activeAnimation.playOnce && activeRepeatsRemaining > 1) {
        --activeRepeatsRemaining;
        remainingDisplayMs = activeAnimation.durationMs;
        dirtyAnimation = true;
        animateDone = false;
        return;
    }
    finishSegment();
}

void AnimationController::tryStartNextAnimation() {
    if (hasActiveAnimation || animationQueueCount == 0) return;
    activeAnimation = animationQueue[0];
    for (uint8_t index = 1; index < animationQueueCount; ++index)
        animationQueue[index - 1] = animationQueue[index];
    --animationQueueCount;
    hasActiveAnimation = true;
    activeRepeatsRemaining = activeAnimation.repeatCount;
    remainingDisplayMs = activeAnimation.durationMs;
}

void AnimationController::selectPlaybackTarget() {
    showAnimation = hasActiveAnimation ? resolvedAnimation(activeAnimation) : base.animation;
    showVersionIndex = hasActiveAnimation ? activeAnimation.versionIndex : base.version;
    showPlaybackRole = hasActiveAnimation ? activeAnimation.playbackRole : FirmwarePlaybackRole::None;
}

void AnimationController::preparePlayback(unsigned long now) {
    if (preparedFrame != PreparedFrame::Unprepared) return;
#if ENABLE_SEQUENCE_AUDIO
    audioPlayer.timelineMs(now); // Also services a finishing fade after the sequence.
    if (synchronizedMode == SynchronizedMode::Sequence) {
        prepareSynchronizedPlayback(now);
        return;
    }
#endif
    if (lastPlaybackUpdateTime == 0)
        lastPlaybackUpdateTime = now;
    const unsigned long elapsed = now - lastPlaybackUpdateTime;
    lastPlaybackUpdateTime = now;
    updateElapsed(elapsed);
    tryStartNextAnimation();
    // The project track replaces repeated home music only. Explicit sequences
    // still resolve their own bindings, even for the same animation.
#if ENABLE_SEQUENCE_AUDIO && !ENABLE_BACKGROUND_MUSIC
    if (!isBusy() && baseAudio.bound()) {
        prepareBasePlayback(now);
        return;
    }
#endif
    const bool frameDue = now - lastFrameTime >= frameInterval;
    if (frameDue)
        lastFrameTime = now;
    preparedFrame = frameDue ? PreparedFrame::Advance : PreparedFrame::Hold;

    if (dirtyAnimation || !showAnimation.valid()) {
        selectPlaybackTarget();
        frameInterval = frameIntervalSlow;
        animateDone = !renderer.setAnimation(
            showAnimation, showVersionIndex, hasActiveAnimation && activeAnimation.playOnce, &frameInterval);
        dirtyAnimation = false;
        preparedFrame = PreparedFrame::FirstFrame;
    } else if (frameDue && !hasActiveAnimation &&
             renderer.willRestartAnimationLoop() &&
             rotateBaseAfterLoop()) {
        selectPlaybackTarget();
        animateDone = !renderer.setAnimation(
            showAnimation, showVersionIndex, false);
        preparedFrame = PreparedFrame::FirstFrame;
    }
}

PlaybackTickResult AnimationController::tick(unsigned long now) {
    preparePlayback(now);
#if ENABLE_SEQUENCE_AUDIO
    if (synchronizedMode != SynchronizedMode::None) return tickSynchronizedPlayback();
#endif
    const PlaybackTickResult result = renderPrepared();
#if defined(STM32F103xB)
    // A slow home frame must leave a polling/prefetch interval before
    // another one. Preserve the timeline of authored sequences and audio.
    if (!hasActiveAnimation && preparedFrame == PreparedFrame::Advance &&
        millis() - now >= 150)
        lastFrameTime = millis();
#endif
    if (hasActiveAnimation && activeAnimation.playOnce &&
        !activeAnimation.isFixedFrame() && animateDone)
        completeActiveAnimation();
    preparedFrame = PreparedFrame::Unprepared;
    return result;
}

PlaybackTickResult AnimationController::renderPrepared() {
    const bool fixed = hasActiveAnimation && activeAnimation.isFixedFrame();
    const bool advance = preparedFrame == PreparedFrame::Advance &&
        !(hasActiveAnimation && activeAnimation.playOnce && animateDone);
    bool frameFailed = false;
    if (preparedFrame == PreparedFrame::FirstFrame && fixed) {
        frameFailed = !renderer.ShowAnimationFrame(showAnimation, showVersionIndex, activeAnimation.frameIndex);
        animateDone = frameFailed;
    } else if (!fixed && (advance || (preparedFrame == PreparedFrame::FirstFrame && !animateDone))) {
        animateDone |= renderer.advanceAnimationFrame();
        frameFailed = renderer.animationFrameFailed();
    }
#if defined(STM32F103xB) && !ENABLE_SEQUENCE_AUDIO
    if (preparedFrame == PreparedFrame::Hold && !fixed &&
        millis() - lastFrameTime + 5 < frameInterval)
        renderer.prefetchStream();
#endif
    if (frameFailed && (hasActiveAnimation || PLAY_BACKGROUND_MUSIC))
        return {PlaybackResult::PlaybackFailed, activeAnimation.playbackRole};
    return {PlaybackResult::Accepted, FirmwarePlaybackRole::None};
}

void AnimationController::startBatteryAnimation() {
    cancelAll();
    showPlaybackRole = FirmwarePlaybackRole::Battery;
    showAnimation = systemAnimation(FirmwarePlaybackRole::Battery);
    showVersionIndex = 0;
    frameInterval = frameIntervalSlow;
    lastFrameTime = 0;
    animateDone = !renderer.setAnimation(showAnimation, showVersionIndex, false, &frameInterval);
    dirtyAnimation = false;
    preparedFrame = PreparedFrame::FirstFrame;
}

void AnimationController::updateBatteryAnimation(unsigned long now) {
    if (now - lastFrameTime < frameInterval) return;
    lastFrameTime = now;
    renderer.advanceAnimationFrame();
}

unsigned long AnimationController::playbackDuration(FirmwarePlaybackRole id) const {
    const auto reference = systemAnimation(id);
    return resources.frameCountFor(reference) * resources.frameIntervalFor(reference, 0, frameIntervalSlow);
}
