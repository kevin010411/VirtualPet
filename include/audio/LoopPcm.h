#pragma once
#include <stdint.h>

// Keep the SD cursor separate from the audible cursor (DMA reads ahead).
// A half may contain the last samples and the beginning of the next pass.
template<class File>
bool fillLoopPcm(File &file, uint32_t length, uint32_t &cursor, uint8_t *out, uint16_t size)
{
    while (size)
    {
        if (cursor == length)
        {
            if (!file.seekSet(0)) return false;
            cursor = 0;
        }
        const uint16_t count = length - cursor < size ? length - cursor : size;
        if (!count || file.read(out, count) != count) return false;
        cursor += count;
        size -= count;
        out += count;
    }
    return true;
}
