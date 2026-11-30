#include <assert.h>
#include "common/FirmwareRandom.h"
#include "controller/StatusSetContract.h"

int main()
{
    StatusSetsConfig statuses = {};
    uint8_t next = 0;
    assert(!statuses.select(next));
    for (uint8_t count = 1; count <= kMaxStatusSets; ++count)
    {
        statuses.count = count;
        uint16_t seen = 0;
        FirmwareRandom::seed(31);
        for (int i = 0; i < count * 60; ++i)
        {
            const auto *set = statuses.select(next);
            assert(set >= statuses.sets && set < statuses.sets + count);
#if ENABLE_SEQUENTIAL_STATUS_SET_SELECTION
            assert(set == &statuses.sets[i % count]);
#endif
            seen |= 1U << (set - statuses.sets);
        }
        assert(seen == (1U << count) - 1);
    }
}
