#ifndef PET_BEHAVIOR_STAT_SLOT_H
#define PET_BEHAVIOR_STAT_SLOT_H

#include <stdint.h>

#include "pet/PetBehaviorTypes.h"

static_assert(kPetBehaviorSlotCount <= 12, "Pet Stat capacity must fit the runtime contract.");

inline uint16_t activePetBehaviorStatMask(const PetBehaviorConfig &config)
{
    uint16_t mask = 0;
    for (uint8_t slot = 0; slot < kPetBehaviorSlotCount; ++slot)
        if (config.stats[slot].active)
            mask |= static_cast<uint16_t>(1U << slot);
    return mask;
}

#endif // PET_BEHAVIOR_STAT_SLOT_H
