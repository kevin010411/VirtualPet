#ifndef TFT_DEBUG_DISPLAY_H
#define TFT_DEBUG_DISPLAY_H

#include "common/AppProfile.h"

#if ENABLE_STARTUP_ERROR_DETAIL || ENABLE_ASSET_ERROR_DETAIL || ENABLE_SAVE_STATUS_DISPLAY
#include <Adafruit_ST7735.h>
#include "common/DebugDisplay.h"

class TftDebugDisplay : public DebugDisplay
{
public:
    explicit TftDebugDisplay(Adafruit_ST7735 *display);

    void showMessage(const char *title, const char *detail) override;
    void render();

private:
    Adafruit_ST7735 *tft;
    char currentTitle[21] = {};
    char currentDetail[21] = {};
    bool active = false;

    void printCentered(const char *text, int16_t y, uint16_t color);
};
#endif

#endif // TFT_DEBUG_DISPLAY_H
