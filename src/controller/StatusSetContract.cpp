#include "controller/StatusSetContract.h"

#include "common/FirmwareRandom.h"

const StatusSetConfig *StatusSetsConfig::select(uint8_t &next) const
{
    if (!count) return nullptr;
#if ENABLE_SEQUENTIAL_STATUS_SET_SELECTION
    const uint8_t index = next % count;
    next = (index + 1) % count;
#else
    (void)next;
    const uint8_t index = FirmwareRandom::below(count);
#endif
    return &sets[index];
}

bool resolvePetStateStatusLevel(const StatusSetCondition &condition, uint8_t state, int64_t &level)
{
    if (!condition.levels || state > 16) return false;
    level = condition.levels - 1;
    const uint16_t bit = state ? 1U << (state - 1) : 0;
    if (condition.petStateMask & bit)
    {
        level = 0;
        uint16_t lower = condition.petStateMask & (bit - 1);
        for (; lower; lower &= lower - 1) ++level;
    }
    return true;
}

bool statusVersion(const StatusSetConfig &set, const RuntimeValueContext &values,
                   uint8_t state, uint8_t &version)
{
    if (!set.animation.valid() || set.conditionCount > kMaxStatusConditions) return false;
    uint16_t index = 0;
    for (uint8_t i = 0; i < set.conditionCount; ++i)
    {
        const auto &condition = set.conditions[i];
        int64_t value;
        const bool found = condition.kind == StatusConditionKind::PetStatusAxis
            ? resolvePetStateStatusLevel(condition, state, value)
            : condition.kind == StatusConditionKind::RuntimeValue && resolveRuntimeValue(condition.valueId, values, value);
        if (!found || !condition.levels) return false;
        index = index * condition.levels + quantizeRuntimeValue(value, condition.minValue, condition.maxValue, condition.levels);
    }
    if (index >= AssetData::kMaxVersions) return false;
    version = static_cast<uint8_t>(index);
    return true;
}
