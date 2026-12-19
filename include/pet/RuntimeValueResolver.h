#pragma once

#include <stdint.h>

// Runtime Value IDs are the bounded, language-neutral scalar vocabulary used
// by every runtime predicate.  IDs 0..2 are reserved for the non-stat axes;
// projected Pet Stats occupy the fixed range beginning at 16.
using RuntimeValueId = uint16_t;
constexpr RuntimeValueId kRuntimeValueStageDays = 0;
constexpr RuntimeValueId kRuntimeValueSpeciesSlot = 1;
constexpr RuntimeValueId kRuntimeValueOutfitSlot = 2;
constexpr RuntimeValueId kRuntimeValuePetStatBase = 16;
constexpr uint8_t kRuntimeValuePetStatCapacity = 12;

constexpr RuntimeValueId runtimeValueIdForPetStat(uint8_t slot) {
    return static_cast<RuntimeValueId>(kRuntimeValuePetStatBase + slot);
}

constexpr bool isRuntimeValueIdPetStat(RuntimeValueId valueId) {
    return valueId >= kRuntimeValuePetStatBase &&
           valueId < kRuntimeValuePetStatBase + kRuntimeValuePetStatCapacity;
}

constexpr uint8_t runtimePetStatSlot(RuntimeValueId valueId) {
    return static_cast<uint8_t>(valueId - kRuntimeValuePetStatBase);
}

struct RuntimeRangePredicate {
    RuntimeValueId valueId = 0;
    int64_t minimum = 0;
    int64_t maximum = 0;
};

// Callers normalize their ownership model into one fixed-capacity value view;
// the resolver never depends on configuration or adapter types.
struct RuntimeValueContext {
    const uint32_t *petStats = nullptr;
    uint16_t activePetStatMask = 0;
    uint32_t stageDays = 0;
    uint8_t speciesSlot = 0;
    uint8_t outfitSlot = 0;
};

constexpr RuntimeValueContext makeRuntimeValueContext(
    const uint32_t *stats, uint16_t activeMask, uint32_t stageDays,
    uint8_t speciesSlot = 0, uint8_t outfitSlot = 0) {
    return {stats, activeMask, stageDays, speciesSlot, outfitSlot};
}

bool resolveRuntimeValue(RuntimeValueId valueId, const RuntimeValueContext &context, int64_t &value);

bool matchesRuntimeRange(const RuntimeRangePredicate &predicate, const RuntimeValueContext &context);

// Status, multidimensional axes and segmented sums all use inclusive bins.
// The quotient is smaller than levels (at most 256), even over all 2^32 values.
inline uint8_t quantizeRuntimeValue(int64_t value, int64_t minimum, int64_t maximum, uint16_t levels) {
    if (levels <= 1 || value <= minimum) return 0;
    if (value >= maximum) return levels - 1;
    const uint64_t span = maximum - minimum + 1;
    const uint64_t scaled = (value - minimum) * levels;
    if (span <= UINT32_MAX && scaled <= UINT32_MAX)
        return uint32_t(scaled) / uint32_t(span);
    // Find the last crossed boundary without a software 64-bit division.
    uint16_t low = 0;
    while (low + 1 < levels) {
        const uint16_t mid = (low + levels) / 2;
        if (mid * span <= scaled) low = mid;
        else levels = mid;
    }
    return low;
}
