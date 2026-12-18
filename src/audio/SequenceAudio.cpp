#include "audio/SequenceAudio.h"
#if ENABLE_SEQUENCE_AUDIO
#if FIRMWARE_MUTE
void SequenceAudioPlayer::prepare(SdFat *, const SequenceAudioRef &) { stop(); }

void SequenceAudioPlayer::start(uint32_t now)
{
    startedAt_ = now;
    timelineStarted_ = true;
}

uint32_t SequenceAudioPlayer::timelineMs(uint32_t now)
{
    return timelineStarted_ ? now - startedAt_ : 0;
}

void SequenceAudioPlayer::stop(bool) { timelineStarted_ = false; }
bool SequenceAudioPlayer::audible() const { return false; }
#else
#if PLAY_BACKGROUND_MUSIC
void SequenceAudioPlayer::resumeBackground(SdFat *sd)
{
    if (background_ || failed_ || SequenceAudioPlatform::active()) return;
    background_ = SequenceAudioPlatform::startBackground(sd, position_);
    failed_ = !background_;
    if (failed_ && firstError_ == SequenceAudioError::None)
        firstError_ = SequenceAudioPlatform::error();
}

void SequenceAudioPlayer::pauseBackground()
{
    if (!background_) return;
    position_ = SequenceAudioPlatform::backgroundPosition();
    SequenceAudioPlatform::stop(false);
    background_ = false;
}
#endif
void SequenceAudioPlayer::prepare(SdFat *sd, const SequenceAudioRef &reference)
{
#if PLAY_BACKGROUND_MUSIC
    if (reference.bound()) pauseBackground();
#endif
    stop();
    prepared_ = reference.bound() && SequenceAudioPlatform::prepare(sd, reference);
    if (reference.bound() && !prepared_ && firstError_ == SequenceAudioError::None)
        firstError_ = SequenceAudioError::ReadFailed;
}
void SequenceAudioPlayer::start(uint32_t now)
{
    timelineStarted_ = true;
    fallbackAt_ = startedAt_ = now;
    lastElapsed_ = 0;
    clockFallback_ = !prepared_ || !SequenceAudioPlatform::start();
    if (prepared_ && clockFallback_ && firstError_ == SequenceAudioError::None)
        firstError_ = SequenceAudioError::HardwareFailed;
}
uint32_t SequenceAudioPlayer::timelineMs(uint32_t now)
{
    SequenceAudioPlatform::service();
#if PLAY_BACKGROUND_MUSIC
    if (background_ && !SequenceAudioPlatform::active())
    {
        // A long display transfer can miss a refill. Resume from the last
        // completed block at home, but do not retry a broken card every tick.
        const auto failure = SequenceAudioPlatform::error();
        if (firstError_ == SequenceAudioError::None) firstError_ = failure;
        failed_ = failure != SequenceAudioError::Underrun;
        pauseBackground();
    }
#endif
    if (!timelineStarted_) return 0;
    const auto failure = SequenceAudioPlatform::error();
    if (failure != SequenceAudioError::None && firstError_ == SequenceAudioError::None)
        firstError_ = failure;
    if (!clockFallback_)
    {
        const uint32_t elapsed = SequenceAudioPlatform::consumedSamples() / 8;
        if (elapsed > lastElapsed_) lastElapsed_ = elapsed;
        if (!SequenceAudioPlatform::active())
        {
            clockFallback_ = true;
            fallbackAt_ = now;
            const uint32_t fromOrigin = now - startedAt_;
            if (fromOrigin > lastElapsed_) lastElapsed_ = fromOrigin;
        }
        return lastElapsed_;
    }
    const uint32_t delta = now - fallbackAt_;
    fallbackAt_ = now;
    lastElapsed_ += delta;
    return lastElapsed_;
}
void SequenceAudioPlayer::stop(bool fade)
{
#if PLAY_BACKGROUND_MUSIC
    if (!background_)
#endif
        SequenceAudioPlatform::stop(fade);
    prepared_ = false;
    timelineStarted_ = false;
}
bool SequenceAudioPlayer::audible() const { return SequenceAudioPlatform::active(); }
#endif
#endif
