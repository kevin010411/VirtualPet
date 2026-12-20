#if defined(C8_FIXED_PANEL) || defined(PLATFORM_MCU_GD32F103CBT6)
#include "platform/FixedPanel.h"
#include <glcdfont.c> // Use the same classic 5x7 glyphs as Adafruit_GFX.
#include <algorithm>
#include <stm32f1xx_ll_spi.h>

namespace {
#if defined(ARDUINO_GENERIC_F103C8TX)
// C8 device messages use printable ASCII. Game text comes from SD bitmaps.
// Constant indices let GCC discard the unused CP437 glyphs at link time.
#define GLYPH(i) font[5*(i)],font[5*(i)+1],font[5*(i)+2],font[5*(i)+3],font[5*(i)+4]
#define ROW(i) GLYPH(i),GLYPH(i+1),GLYPH(i+2),GLYPH(i+3),GLYPH(i+4),GLYPH(i+5),GLYPH(i+6),GLYPH(i+7)
const uint8_t ascii[] = {
    ROW(32), ROW(40), ROW(48), ROW(56), ROW(64), ROW(72),
    ROW(80), ROW(88), GLYPH(96), GLYPH(123), GLYPH(124), GLYPH(125), GLYPH(126)
};
#undef ROW
#undef GLYPH
#endif
// STM32duino's blocking transfer has no bound inside its flag polling loops.
// A byte at the configured panel clock takes far less than 4096 polls.
bool waitForFlag(uint32_t mask, uint32_t expected) {
    for (unsigned remaining = 4096; remaining; --remaining)
        if ((SPI2->SR & mask) == expected) return true;
    return false;
}
}

void FixedPanel::sendByte(uint8_t value) {
    if (failed) return;
    if (waitForFlag(SPI_SR_TXE, SPI_SR_TXE)) {
        LL_SPI_TransmitData8(SPI2, value);
        if (waitForFlag(SPI_SR_RXNE, SPI_SR_RXNE)) {
            (void)LL_SPI_ReceiveData8(SPI2);
            if (waitForFlag(SPI_SR_BSY, 0)) return;
        }
    }
    failed = true;
}

void FixedPanel::begin() {
    pinMode(cs, OUTPUT);
    digitalWriteFast(digitalPinToPinName(cs), HIGH);
    pinMode(dc, OUTPUT);
    digitalWriteFast(digitalPinToPinName(dc), HIGH);
}

void FixedPanel::startWrite() {
    failed = false;
    spi.beginTransaction(SPISettings(speed, MSBFIRST, SPI_MODE0));
    digitalWriteFast(digitalPinToPinName(cs), LOW);
}

void FixedPanel::endWrite() {
    digitalWriteFast(digitalPinToPinName(cs), HIGH);
    spi.endTransaction();
    if (failed) {
        // Release CS before clearing a stalled transfer. SPI1 belongs to the SD card.
        const uint32_t control = SPI2->CR1;
        __HAL_RCC_SPI2_FORCE_RESET();
        __HAL_RCC_SPI2_RELEASE_RESET();
        SPI2->CR1 = control & ~SPI_CR1_SPE;
        SPI2->CR1 = control | SPI_CR1_SPE;
    }
}

void FixedPanel::command(uint8_t cmd) {
    digitalWriteFast(digitalPinToPinName(dc), LOW);
    sendByte(cmd);
    digitalWriteFast(digitalPinToPinName(dc), HIGH);
}

void FixedPanel::sendCommand(uint8_t cmd, const uint8_t *args, unsigned length) {
    // Controller commands must also be possible while the panel is waking.
    FixedPanel::startWrite();
    command(cmd);
    while (length-- && !failed) sendByte(*args++);
    endWrite();
}

void FixedPanel::displayInit(const uint8_t *commands) {
    for (unsigned n = *commands++; n; --n) {
        const uint8_t cmd = *commands++;
        const uint8_t count = *commands++;
        sendCommand(cmd, commands, count);
        commands += count;
    }
}

void FixedPanel::setAddrWindow(int x, int y, int w, int h) {
    x += _xstart;
    y += _ystart;
    auto range = [&](uint8_t axis, int start, int length) {
        command(axis);
        sendWord(start);
        sendWord(start + length - 1);
    };
    range(ST77XX_CASET, x, w);
    range(ST77XX_RASET, y, h);
    command(ST77XX_RAMWR);
}

void FixedPanel::writePixels(const uint16_t *pixels, size_t count) {
    while (count-- && !failed) sendWord(*pixels++);
}

void FixedPanel::writeFillRect(int x, int y, int w, int h, uint16_t color) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    w = std::min(w, width() - x);
    h = std::min(h, height() - y);
    if (w <= 0 || h <= 0) return;
    setAddrWindow(x, y, w, h);
    for (int n = w * h; n && !failed; --n) sendWord(color);
}

void FixedPanel::fillRect(int x, int y, int w, int h, uint16_t color) {
    startWrite();
    writeFillRect(x, y, w, h, color);
    endWrite();
}

void FixedPanel::drawRGBBitmap(int x, int y, const uint16_t *pixels, int w, int h) {
    const int left = std::max(x, 0), top = std::max(y, 0);
    const int cols = std::min(x + w, width()) - left;
    const int rows = std::min(y + h, height()) - top;
    if (cols <= 0 || rows <= 0) return;
    startWrite();
    setAddrWindow(left, top, cols, rows);
    for (int row = 0; row < rows; ++row)
        writePixels(pixels + (top - y + row) * w + (left - x), cols);
    endWrite();
}

void FixedPanel::drawRect(int x, int y, int w, int h, uint16_t color) {
    startWrite();
    writeFillRect(x, y, w, 1, color);
    writeFillRect(x, y + h - 1, w, 1, color);
    writeFillRect(x, y, 1, h, color);
    writeFillRect(x + w - 1, y, 1, h, color);
    endWrite();
}

void FixedPanel::drawLine(int x, int y, int x1, int y1, uint16_t color) {
    const bool steep = abs(y1 - y) > abs(x1 - x);
    if (steep) { std::swap(x, y); std::swap(x1, y1); }
    if (x > x1) { std::swap(x, x1); std::swap(y, y1); }
    const int dx = x1 - x, dy = abs(y1 - y), step = y < y1 ? 1 : -1;
    int error = dx / 2;
    startWrite();
    for (; x <= x1; ++x) {
        writePixel(steep ? y : x, steep ? x : y, color);
        error -= dy;
        if (error < 0) { y += step; error += dx; }
    }
    endWrite();
}

size_t FixedPanel::write(uint8_t value) {
    if (value == '\r') return 1;
    if (value == '\n' || (wrap && cursorX + 6 * scale > width())) {
        cursorX = 0;
        cursorY += 8 * scale;
        if (value == '\n') return 1;
    }
#if defined(ARDUINO_GENERIC_F103C8TX)
    // Device diagnostics use capitals. Game art and text cards are SD bitmaps.
    if (value >= 'a' && value <= 'z') value -= 'a' - 'A';
    value = (value < 32 || value > 126 ? '?' : value) - 32;
    if (value > 64) value -= 26;
    const auto *glyphs = ascii;
#else
    if (value >= 176) ++value; // Classic GFX CP437 compatibility.
    const auto *glyphs = font;
#endif
    startWrite();
    for (int col = 0; col < 6; ++col) {
        uint8_t bits = col < 5 ? glyphs[5 * value + col] : 0;
        for (int row = 0; row < 8; ++row, bits >>= 1)
            if ((bits & 1) || ink != paper)
                writeFillRect(cursorX + col * scale, cursorY + row * scale,
                              scale, scale, (bits & 1) ? ink : paper);
    }
    endWrite();
    cursorX += 6 * scale;
    return 1;
}
#endif
