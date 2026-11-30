#ifndef STATUS_SET_CONTRACT_H
#define STATUS_SET_CONTRACT_H

#include <stddef.h>
#include <stdint.h>
#include "resources/AssetRuntimeContract.h"
#include "pet/RuntimeValueResolver.h"

struct ActivePetState;

constexpr uint8_t kMaxStatusSets = 5;
constexpr uint8_t kMaxStatusConditions = 3;

enum class StatusConditionKind : uint8_t
{
    RuntimeValue,
    PetStatusAxis,
};

struct StatusSetCondition
{
    StatusConditionKind kind;
    RuntimeValueId valueId;
    uint16_t petStateMask;
    uint8_t levels;
    int64_t minValue;
    int64_t maxValue;
};

struct StatusSetConfig
{
    AssetData::AnimationRef animation;
    StatusSetCondition conditions[kMaxStatusConditions];
    uint8_t conditionCount;
    uint16_t versionCount;
};

struct StatusSetsConfig
{
    StatusSetConfig sets[kMaxStatusSets];
    uint8_t count;
    const StatusSetConfig *select(uint8_t &next) const;
};

bool resolvePetStateStatusLevel(
    const StatusSetCondition &condition,
    const ActivePetState &activePetState,
    int64_t &level);

bool statusVersion(const StatusSetConfig &set, const RuntimeValueContext &values,
                   const ActivePetState &state, uint8_t &version);

#endif // STATUS_SET_CONTRACT_H
