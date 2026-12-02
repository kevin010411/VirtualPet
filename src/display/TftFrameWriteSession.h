#pragma once

#include <Adafruit_ST7735.h>

class TftFrameWriteSession
{
public:
    TftFrameWriteSession(Adafruit_ST7735 *display,
                         bool enabled,
                         int x,
                         int y,
                         uint16_t width,
                         uint16_t height)
        : tft(enabled ? display : nullptr)
    {
        if (tft == nullptr)
            return;

        tft->startWrite();
        tft->setAddrWindow(x, y, width, height);
    }

    ~TftFrameWriteSession()
    {
        finish();
    }

    void finish()
    {
        if (tft != nullptr)
        {
            tft->endWrite();
            tft = nullptr;
        }
    }

private:
    Adafruit_ST7735 *tft;
};
