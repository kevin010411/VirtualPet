#pragma once

#include <stdint.h>

namespace LittleEndian
{
inline uint16_t readU16(const uint8_t *bytes)
{
    return static_cast<uint16_t>(bytes[0] | (static_cast<uint16_t>(bytes[1]) << 8));
}

inline int16_t readI16(const uint8_t *bytes)
{
    return static_cast<int16_t>(readU16(bytes));
}

inline uint32_t readU32(const uint8_t *bytes)
{
    return static_cast<uint32_t>(bytes[0]) |
           (static_cast<uint32_t>(bytes[1]) << 8) |
           (static_cast<uint32_t>(bytes[2]) << 16) |
           (static_cast<uint32_t>(bytes[3]) << 24);
}

inline int32_t readI32(const uint8_t *bytes)
{
    return static_cast<int32_t>(readU32(bytes));
}

inline int64_t readI64(const uint8_t *bytes)
{
    const uint64_t bits = readU32(bytes) | (static_cast<uint64_t>(readU32(bytes + 4)) << 32);
    return static_cast<int64_t>(bits);
}
}
