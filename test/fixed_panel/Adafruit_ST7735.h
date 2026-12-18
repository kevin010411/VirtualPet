#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

constexpr int HIGH = 1, LOW = 0, OUTPUT = 1, MSBFIRST = 1, SPI_MODE0 = 0;
constexpr uint8_t ST77XX_CASET = 0x2a, ST77XX_RASET = 0x2b, ST77XX_RAMWR = 0x2c;
constexpr uint8_t ST77XX_SLPIN = 0x10, ST77XX_SLPOUT = 0x11, ST77XX_DISPON = 0x29, ST77XX_DISPOFF = 0x28;

struct Print { virtual size_t write(uint8_t) = 0; };
struct SPISettings { SPISettings(uint32_t, int, int) {} };
inline int pins[2] = {};
inline int digitalPinToPinName(int pin) { return pin; }
inline void pinMode(int, int) {}
inline void digitalWriteFast(int pin, int level) { pins[pin] = level; }

// Mark opcodes above the 16-bit pixel range so command/data transitions are checked too.
struct SPIClass
{
    std::vector<int> words;
    int depth = 0;
    void beginTransaction(SPISettings) { ++depth; }
    void endTransaction() { --depth; }
};
