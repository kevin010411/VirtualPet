#pragma once
#include <stdint.h>

namespace AudioDma
{
constexpr uint16_t kHalfSamples = 512;
constexpr uint16_t kRingSamples = 2 * kHalfSamples;

// completed is the last boundary handled by the IRQ. The DMA counter keeps
// moving with IRQs masked, so measure the forward distance in the entire ring.
// The IRQ stops playback on underrun before a whole ring can go unserviced.
constexpr uint32_t consumed(uint32_t completed, uint16_t remaining)
{
    const uint32_t cursor = kRingSamples - remaining;
    return completed + (cursor - completed) % kRingSamples;
}

constexpr uint32_t consumed(uint32_t position, uint16_t remaining, uint16_t ringBoundary)
{
    return position + (consumed(ringBoundary, remaining) - ringBoundary);
}
}
