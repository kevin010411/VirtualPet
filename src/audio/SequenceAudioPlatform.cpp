#include "audio/SequenceAudio.h"
#if ENABLE_SEQUENCE_AUDIO && !FIRMWARE_MUTE
#include <Arduino.h>
#include "audio/LoopPcm.h"
#include <SdFat.h>
#if !defined(HAL_TIM_MODULE_DISABLED)
#include <HardwareTimer.h>
#endif
#include <string.h>
#include "platform/BoardConfig.h"
#include "AudioSampleTimer.h"
#include "AudioDmaProgress.h"

namespace
{
using AudioDma::kHalfSamples;
constexpr uint16_t kFadeSamples = 160; // 20ms at 8kHz.
SdBaseFile audioFile;
uint8_t samples[2 * kHalfSamples];
volatile uint8_t refillMask = 0;
volatile uint32_t completed = 0;
volatile bool running = false;
volatile uint16_t fadeRemaining = 0;
uint16_t fadeCursor = 0;
uint32_t sampleCount = 0, loaded = 0;
#if PLAY_BACKGROUND_MUSIC
bool looping = false;
// The song cursor can wrap or resume independently of the DMA ring.
volatile uint16_t ringBoundary = 0;
#endif
volatile SequenceAudioError failure = SequenceAudioError::None;

void silenceHardware()
{
    AUDIO_SAMPLE_TIMER->DIER = 0;
    AUDIO_SAMPLE_TIMER->CR1 = 0;
    AUDIO_DMA_CHANNEL->CCR &= ~DMA_CCR_EN;
    TIM2->CCR3 = 128;
    digitalWrite(BoardConfig::AudioAmpEnablePin, LOW);
    TIM2->CR1 = 0;
    running = false;
    fadeRemaining = 0;
}
bool fillHalf(uint8_t half)
{
    const uint32_t available = sampleCount - loaded;
    const uint16_t count = available < kHalfSamples ? available : kHalfSamples;
    uint8_t *const destination = samples + half * kHalfSamples;
#if PLAY_BACKGROUND_MUSIC
    if (looping) return fillLoopPcm(audioFile, sampleCount, loaded, destination, kHalfSamples);
#endif
    if (count && audioFile.read(destination, count) != count) return false;
    memset(destination + count, 128, kHalfSamples - count);
    loaded += count;
    return true;
}
}

extern "C" void AUDIO_DMA_IRQ_HANDLER()
{
    const uint32_t flags = DMA1->ISR;
    DMA1->IFCR = AUDIO_DMA_CLEAR;
    if (flags & AUDIO_DMA_ERROR)
    {
        failure = SequenceAudioError::HardwareFailed;
        silenceHardware();
        return;
    }
    if (!running || fadeRemaining) return;
    // A stale half must never be replayed. Refill happens only in the main
    // loop; IRQ never accesses SD or shares its SPI bus with the display.
    for (uint8_t half = 0; half < 2; ++half)
    {
        const uint32_t flag = half == 0 ? AUDIO_DMA_HALF : AUDIO_DMA_FULL;
        if (!(flags & flag)) continue;
#if PLAY_BACKGROUND_MUSIC
        ringBoundary = half == 0 ? kHalfSamples : 0;
#endif
        completed += kHalfSamples;
        if (completed >= sampleCount)
        {
#if PLAY_BACKGROUND_MUSIC
            if (looping) completed -= sampleCount;
            else
#endif
            { silenceHardware(); return; }
        }
        const uint8_t next = uint8_t(1U << (1U - half));
        if ((refillMask & next) || (flags & AUDIO_DMA_HALF && flags & AUDIO_DMA_FULL))
        {
            failure = SequenceAudioError::Underrun;
            silenceHardware();
            return;
        }
        refillMask |= uint8_t(1U << half);
    }
}

// During a short fade DMA stops and the sample-rate IRQ ramps to silence.
#if defined(HAL_TIM_MODULE_DISABLED)
extern "C" void AUDIO_TIMER_IRQ_HANDLER()
#else
static void audioFadeTick()
#endif
{
    AUDIO_SAMPLE_TIMER->SR = 0;
    if (fadeRemaining == 0) return;
    --fadeRemaining;
    const int32_t value = int32_t(samples[fadeCursor]) - 128;
    fadeCursor = (fadeCursor + 1) % (2 * kHalfSamples);
    TIM2->CCR3 = 128 + value * fadeRemaining / kFadeSamples;
    if (fadeRemaining == 0) silenceHardware();
}

namespace SequenceAudioPlatform
{
#if PLAY_BACKGROUND_MUSIC
bool startBackground(SdFat *sd, uint32_t position)
{
    stop(false);
    looping = true;
    failure = SequenceAudioError::None;
    refillMask = 0;
    loaded = completed = position;
    if (sd && audioFile.open("/bgm.data", O_RDONLY))
    {
        sampleCount = audioFile.fileSize();
        if (audioFile.seekSet(position) && fillHalf(0) && fillHalf(1)) return start();
    }
    failure = SequenceAudioError::ReadFailed;
    audioFile.close();
    return false;
}

uint32_t backgroundPosition()
{
    return consumedSamples() % sampleCount;
}
#endif
bool prepare(SdFat *sd, const SequenceAudioRef &reference)
{
    stop(false);
    failure = SequenceAudioError::None;
#if PLAY_BACKGROUND_MUSIC
    looping = false;
#endif
    sampleCount = reference.sampleCount;
    loaded = completed = 0;
    refillMask = 0;
    if (sd == nullptr || !sampleCount ||
        !audioFile.open("/audio.data", O_RDONLY) ||
        !audioFile.seekSet(reference.offset) || !fillHalf(0) || !fillHalf(1))
    {
        failure = SequenceAudioError::ReadFailed;
        audioFile.close();
        return false;
    }
    return true;
}
bool start()
{
    if (failure != SequenceAudioError::None || sampleCount == 0) return false;
#if PLAY_BACKGROUND_MUSIC
    ringBoundary = 0;
#endif
#if !defined(HAL_TIM_MODULE_DISABLED)
    static HardwareTimer sampleTimer(AUDIO_SAMPLE_TIMER);
    sampleTimer.pause();
    sampleTimer.setPrescaleFactor(72);
    sampleTimer.setOverflow(125, TICK_FORMAT);
    sampleTimer.attachInterrupt(audioFadeTick);
#endif
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_TIM2_CLK_ENABLE();
    AUDIO_TIMER_CLOCK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();
    GPIO_InitTypeDef gpio = {};
    gpio.Pin = GPIO_PIN_2;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &gpio);
    pinMode(BoardConfig::AudioAmpEnablePin, OUTPUT);
    digitalWrite(BoardConfig::AudioAmpEnablePin, LOW);
    // F103 timer clock doubles PCLK1 when APB1 prescaler is not unity.
    uint32_t timerHz = HAL_RCC_GetPCLK1Freq();
    if ((RCC->CFGR & RCC_CFGR_PPRE1) != 0) timerHz *= 2;
    TIM2->CR1 = 0;
    TIM2->PSC = 0;
    TIM2->ARR = 255;
    TIM2->CCR3 = 128;
    TIM2->CCMR2 = TIM_CCMR2_OC3M_1 | TIM_CCMR2_OC3M_2 | TIM_CCMR2_OC3PE;
    TIM2->CCER = TIM_CCER_CC3E;
    TIM2->EGR = TIM_EGR_UG;
    TIM2->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
    AUDIO_SAMPLE_TIMER->CR1 = 0;
    AUDIO_SAMPLE_TIMER->PSC = timerHz / 1000000UL - 1;
    AUDIO_SAMPLE_TIMER->ARR = 124;
    AUDIO_SAMPLE_TIMER->CNT = 0;
    AUDIO_SAMPLE_TIMER->EGR = TIM_EGR_UG;
    AUDIO_SAMPLE_TIMER->SR = 0;
    AUDIO_DMA_CHANNEL->CCR = 0;
    DMA1->IFCR = AUDIO_DMA_CLEAR;
    AUDIO_DMA_CHANNEL->CPAR = reinterpret_cast<uint32_t>(&TIM2->CCR3);
    AUDIO_DMA_CHANNEL->CMAR = reinterpret_cast<uint32_t>(samples);
    AUDIO_DMA_CHANNEL->CNDTR = 2 * kHalfSamples;
    // DMA zero-extends each 8-bit PCM sample for the 16-bit compare write.
    AUDIO_DMA_CHANNEL->CCR = DMA_CCR_DIR | DMA_CCR_CIRC | DMA_CCR_MINC |
        DMA_CCR_PSIZE_0 | DMA_CCR_PL_1 |
        DMA_CCR_HTIE | DMA_CCR_TCIE | DMA_CCR_TEIE | DMA_CCR_EN;
    NVIC_SetPriority(AUDIO_DMA_IRQ, 2);
    NVIC_EnableIRQ(AUDIO_DMA_IRQ);
    NVIC_SetPriority(AUDIO_TIMER_IRQ, 2);
    NVIC_EnableIRQ(AUDIO_TIMER_IRQ);
    running = true;
    digitalWrite(BoardConfig::AudioAmpEnablePin, HIGH);
    AUDIO_SAMPLE_TIMER->DIER = TIM_DIER_UDE;
    AUDIO_SAMPLE_TIMER->CR1 = TIM_CR1_CEN;
    return true;
}
void service()
{
    if (!running || fadeRemaining) return;
    for (uint8_t half = 0; half < 2; ++half)
    {
        const uint8_t bit = uint8_t(1U << half);
        if (!(refillMask & bit)) continue;
        if (!fillHalf(half))
        {
            failure = SequenceAudioError::ReadFailed;
            silenceHardware();
            return;
        }
        __disable_irq();
        refillMask &= ~bit;
        __enable_irq();
    }
}
uint32_t consumedSamples()
{
    __disable_irq();
    const uint32_t blocks = completed;
#if PLAY_BACKGROUND_MUSIC
    const uint16_t boundary = ringBoundary;
#endif
    const uint16_t remain = AUDIO_DMA_CHANNEL->CNDTR;
    const bool playing = running && !fadeRemaining;
    __enable_irq();
#if PLAY_BACKGROUND_MUSIC
    return playing ? AudioDma::consumed(blocks, remain, boundary) : blocks;
#else
    return playing ? AudioDma::consumed(blocks, remain) : blocks;
#endif
}
bool active() { return running; }
SequenceAudioError error() { return failure; }
void stop(bool fade)
{
    if (fade && running && !fadeRemaining)
    {
        AUDIO_DMA_CHANNEL->CCR &= ~DMA_CCR_EN;
        fadeCursor = (2 * kHalfSamples - AUDIO_DMA_CHANNEL->CNDTR) % (2 * kHalfSamples);
        fadeRemaining = kFadeSamples;
        AUDIO_SAMPLE_TIMER->DIER = TIM_DIER_UIE;
    }
    else if (!fade)
    {
        // Registers cannot be touched before peripheral clocks are enabled.
        if (running) silenceHardware();
        pinMode(BoardConfig::AudioAmpEnablePin, OUTPUT);
        digitalWrite(BoardConfig::AudioAmpEnablePin, LOW);
    }
    audioFile.close();
}
}
#endif
