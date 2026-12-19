#pragma once

#include <Adafruit_ST7735.h>

// Fixed 128x160 portrait panel on hardware SPI. The caller owns the reset pin.
// write* methods share an active transaction with the frame DMA path.
class FixedPanel : public Print {
public:
    FixedPanel(SPIClass *bus, int8_t cs, int8_t dc, int8_t) : spi(*bus), cs(cs), dc(dc) {}
    static constexpr int width() { return 128; }
    static constexpr int height() { return 160; }
    void setSPISpeed(uint32_t hz) { speed = hz; }
    void enableSleep(bool sleep) { sendCommand(sleep ? ST77XX_SLPIN : ST77XX_SLPOUT); }
    void enableDisplay(bool on) { sendCommand(on ? ST77XX_DISPON : ST77XX_DISPOFF); }
    virtual void startWrite();
    void endWrite();
    bool transferOk() const { return !failed; }
    void setAddrWindow(int x, int y, int w, int h);
    void writePixels(const uint16_t *pixels, size_t count);
    void writeFillRect(int x, int y, int w, int h, uint16_t color);
    void writePixel(int x, int y, uint16_t c) { writeFillRect(x, y, 1, 1, c); }
    void fillRect(int x, int y, int w, int h, uint16_t color);
    void fillScreen(uint16_t c) { fillRect(0, 0, width(), height(), c); }
    void drawRGBBitmap(int x, int y, const uint16_t *pixels, int w, int h);
    void drawLine(int x, int y, int x1, int y1, uint16_t color);
    void drawRect(int x, int y, int w, int h, uint16_t color);

    void setTextSize(uint8_t value) { scale = value; }
    void setCursor(int x, int y) { cursorX = x; cursorY = y; }
    void setTextWrap(bool value) { wrap = value; }
    void setTextColor(uint16_t fg, uint16_t bg) { ink = fg; paper = bg; }
    void setTextColor(uint16_t fg) { setTextColor(fg, fg); }
    size_t write(uint8_t value) override;

protected:
    void begin();
    void sendCommand(uint8_t cmd, const uint8_t *args = nullptr, unsigned length = 0);
    void displayInit(const uint8_t *commands);
    uint8_t _xstart = 0, _ystart = 0;

private:
    bool failed = false;
    void command(uint8_t cmd);
    void sendByte(uint8_t value);
    void sendWord(uint16_t value) { sendByte(value >> 8); sendByte(value); }
    SPIClass &spi;
    const int8_t cs, dc;
    uint32_t speed = 32000000;
    int16_t cursorX = 0, cursorY = 0;
    uint16_t ink = 0xffff, paper = 0xffff;
    uint8_t scale = 1;
    bool wrap = true;
};
