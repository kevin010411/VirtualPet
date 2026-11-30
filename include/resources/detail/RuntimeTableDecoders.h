#pragma once

#include "resources/RuntimeContract.h"
#include "resources/detail/RuntimeTableReader.h"

namespace RuntimeTableInternal
{
template<typename T, size_t Capacity, typename Count>
bool readBank(const RuntimeTable &table, SectionType type, T (&records)[Capacity], Count &count)
{
    const Section *section = table.find(type);
    if (section && section->count > Capacity) return false;
    count = section ? section->count : 0;
    return count == 0 || table.source.readAt(table.source.context, section->offset,
        reinterpret_cast<uint8_t *>(records), size_t(count) * sizeof(T));
}

// Decode into the caller's storage using the same open table snapshot.
// Caller zero-initializes config; presentation follows behavior and uses the decoded
// stat slots. A failed decode invalidates the in-progress configuration.
bool decodeRuntimeTableBehavior(const RuntimeTable &table,
                                const AssetData::RuntimeManifest &manifest,
                                uint8_t speciesSlot,
                                uint8_t outfitSlot,
                                RuntimeContract &config);

bool decodeRuntimePresentation(const RuntimeTable &table,
                               uint8_t speciesSlot,
                               uint8_t outfitSlot,
                               RuntimeContract &config);
} // namespace RuntimeTableInternal
