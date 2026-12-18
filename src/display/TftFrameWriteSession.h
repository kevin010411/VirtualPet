#pragma once

#include "platform/Panel.h"

class TftFrameWriteSession
{
public:
    TftFrameWriteSession(Panel *display,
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
    Panel *tft;
};
