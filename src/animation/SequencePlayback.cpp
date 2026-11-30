#include "resources/AssetResources.h"
#include "animation/AnimationController.h"
#if ENABLE_SEQUENCE_AUDIO
#include "display/Renderer.h"

void AnimationController::prepareBasePlayback(unsigned long now)
{
    uint32_t elapsed = (synchronizedMode == SynchronizedMode::Base) && timelineStarted ? audioPlayer.timelineMs(now) : 0;
    bool restart = synchronizedMode != SynchronizedMode::Base;
    if (!restart && timelineStarted && elapsed >= baseLoopDuration)
    {
        // Rotation keeps its existing ten complete loops per Version selection.
        // A late tick skips frames within this loop, not whole authored loops.
        baseRotation.onLoopCompletedAndRotateIfDue(resources);
        restart = true;
    }
    if (restart)
    {
        audioPlayer.stop();
        audioPlayer.prepare(resources.sdCard(), baseAudio);
        synchronizedMode = SynchronizedMode::Base;
        timelineStarted = false;
        elapsed = 0;
        showAnimation = baseRotation.selectedAnimation();
        showVersionIndex = baseRotation.selectedVersion();
        showPlaybackRole = FirmwarePlaybackRole::None;
        frameInterval = resources.frameIntervalFor(showAnimation, showVersionIndex, frameIntervalSlow);
        if (frameInterval == 0) frameInterval = 1;
        baseLoopDuration = uint32_t(resources.frameCountFor(showAnimation, showVersionIndex)) * frameInterval;
        animateDone = !renderer.setAnimation(showAnimation, showVersionIndex, false);
        dirtyAnimation = false;
    }
    const uint16_t frame = uint16_t(elapsed / frameInterval + 1);
    const bool frameDue = restart || dirtyAnimation || frame != synchronizedFrame;
    preparedFrame = frameDue ? PreparedFrame::Advance : PreparedFrame::Hold;
    synchronizedFrame = frame;
    dirtyAnimation = false;
}

void AnimationController::prepareSynchronizedPlayback(unsigned long now)
{
    uint32_t elapsed = timelineStarted ? audioPlayer.timelineMs(now) : 0;
    const uint32_t remaining = synchronizedDurationMs[synchronizedSegment] - synchronizedSegmentElapsedMs;
    const uint32_t passDuration = remaining < synchronizedPassMs[synchronizedSegment] ? remaining : synchronizedPassMs[synchronizedSegment];
    if (timelineStarted && elapsed >= passDuration)
    {
        audioPlayer.stop(true);
        timelineStarted = false;
        synchronizedSegmentElapsedMs += passDuration;
        if (synchronizedSegmentElapsedMs >= synchronizedDurationMs[synchronizedSegment])
        {
            synchronizedSegmentElapsedMs = 0;
            ++synchronizedSegment;
        }
        if (synchronizedSegment >= animationQueueCount)
        {
            if (sequenceLoops) synchronizedSegment = 0;
            else
            {
                synchronizedMode = SynchronizedMode::None;
                animationQueueCount = 0;
                hasActiveAnimation = false;
                dirtyAnimation = true;
                preparedFrame = PreparedFrame::Unprepared;
                lastPlaybackUpdateTime = now;
                preparePlayback(now);
                return;
            }
        }
        synchronizedTargetPending = true;
        elapsed = 0;
    }
    activeAnimation = animationQueue[synchronizedSegment];
    hasActiveAnimation = true;
    showAnimation = resolvedAnimation(activeAnimation);
    showVersionIndex = activeAnimation.versionIndex;
    showPlaybackRole = activeAnimation.playbackRole;
    const uint32_t interval = synchronizedIntervalMs[synchronizedSegment];
    const uint16_t frame = activeAnimation.isFixedFrame() ? activeAnimation.frameIndex :
        uint16_t(elapsed / interval + 1);
    const bool targetChanged = synchronizedTargetPending;
    preparedFrame = targetChanged || frame != synchronizedFrame
        ? PreparedFrame::Advance : PreparedFrame::Hold;
    if (targetChanged)
    {
        audioPlayer.prepare(resources.sdCard(), audioFor(showAnimation));
        renderer.setAnimation(showAnimation, showVersionIndex, true);
        synchronizedTargetPending = false;
    }
    synchronizedFrame = frame;
}

PlaybackTickResult AnimationController::tickSynchronizedPlayback()
{
    const bool failed = preparedFrame == PreparedFrame::Advance &&
        !renderer.ShowAnimationFrame(showAnimation, showVersionIndex, synchronizedFrame);
    if (!timelineStarted)
    {
        // Display transfer completes before the sample clock begins. Render
        // failures remain visual failures; they do not roll back Action Effects.
        audioPlayer.start(millis());
        timelineStarted = true;
    }
    preparedFrame = PreparedFrame::Unprepared;
    if (failed) return {PlaybackResult::PlaybackFailed, showPlaybackRole};
    return {PlaybackResult::Accepted, FirmwarePlaybackRole::None};
}
#endif
