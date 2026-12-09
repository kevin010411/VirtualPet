#include "common/Crc32.h"

namespace
{
constexpr uint32_t nibbleCrc(uint32_t crc)
{
    for (unsigned bit = 0; bit < 4; ++bit)
        crc = (crc >> 1) ^ ((crc & 1U) ? 0xEDB88320UL : 0U);
    return crc;
}
constexpr uint32_t table[] = {
    nibbleCrc(0), nibbleCrc(1), nibbleCrc(2), nibbleCrc(3),
    nibbleCrc(4), nibbleCrc(5), nibbleCrc(6), nibbleCrc(7),
    nibbleCrc(8), nibbleCrc(9), nibbleCrc(10), nibbleCrc(11),
    nibbleCrc(12), nibbleCrc(13), nibbleCrc(14), nibbleCrc(15),
};
}

uint32_t Integrity::crc32Update(uint32_t crc, const uint8_t *data, size_t length)
{
    for (size_t index = 0; index < length; ++index)
    {
        crc ^= data[index];
        crc = (crc >> 4) ^ table[crc & 0xFU];
        crc = (crc >> 4) ^ table[crc & 0xFU];
    }
    return crc;
}

uint32_t Integrity::crc32(const uint8_t *data, size_t length)
{
    return ~crc32Update(0xFFFFFFFFUL, data, length);
}
