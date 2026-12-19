#pragma once

#include <stdint.h>

// Shared, allocation-free randomness for firmware choices. A zero seed leaves
// the current sequence unchanged, matching Arduino randomSeed(0).
namespace FirmwareRandom {
void seed(uint32_t value);
uint16_t below(uint16_t upperExclusive);
uint32_t belowWide(uint32_t upperExclusive);
}
