#ifndef BUNDLE_READER_ON_ACCESS_ADAFRUIT_ST7735_H
#define BUNDLE_READER_ON_ACCESS_ADAFRUIT_ST7735_H

#include <stddef.h>
#include <stdint.h>
#include <vector>

constexpr uint16_t ST77XX_BLACK = 0;
constexpr uint16_t ST77XX_RED = 0xF800;

class Adafruit_ST7735
{
public:
    int width() const { return 128; }
    int height() const { return 160; }
    void fillRect(int, int, int, int, uint16_t) {}
    void setTextColor(uint16_t, uint16_t) {}
    void setCursor(int, int) {}
    void print(const char *) {}
    void startWrite() {}
    struct Window { int x, y, w, h; };
    std::vector<Window> windows;
    void setAddrWindow(int x, int y, uint16_t w, uint16_t h) { windows.push_back({x, y, w, h}); }
    void endWrite() {}
    void writePixels(uint16_t *data, uint32_t count) { pixels.insert(pixels.end(), data, data + count); }
    void drawRGBBitmap(int, int, uint16_t *, uint16_t, uint16_t) {}

    std::vector<uint16_t> pixels;
};

#endif
