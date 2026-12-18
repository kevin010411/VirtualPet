#include "platform/CalibratedST7735.h"

CalibratedST7735::CalibratedST7735(SPIClass *spiClass, int8_t cs, int8_t dc, int8_t rst)
    : PanelDriver(spiClass, cs, dc, rst)
{
}

void CalibratedST7735::setDisplayOffset(int8_t col, int8_t row)
{
#if !defined(C8_FIXED_PANEL) && !defined(PLATFORM_MCU_GD32F103CBT6)
    setColRowStart(col, row);
#endif
    _xstart = col;
    _ystart = row;
}

void CalibratedST7735::beginWake()
{
    enableSleep(false);
    wakeStartedUs = micros();
    waitingForWake = true;
}

bool CalibratedST7735::wakeDelayPending() const
{
    return waitingForWake && micros() - wakeStartedUs < 60000UL;
}

void CalibratedST7735::waitUntilWritable()
{
    if (startupDisplayOn())
        while (!advanceStartup(millis())) __WFI();
    if (!waitingForWake) return;
    while (wakeDelayPending()) __WFI();
    waitingForWake = false;
}

void CalibratedST7735::startWrite()
{
    waitUntilWritable();
    PanelDriver::startWrite();
}

void CalibratedST7735::beginStartup(unsigned long now)
{
    begin();
    sendCommand(ST77XX_SWRESET);
    startupPhase = StartupPhase::SoftwareReset;
    startupDeadline = now + 150;
}

bool CalibratedST7735::advanceStartup(unsigned long now)
{
    if (startupPhase == StartupPhase::Ready)
        return true;
    if (startupPhase == StartupPhase::Idle || static_cast<long>(now - startupDeadline) < 0)
        return false;

    switch (startupPhase)
    {
    case StartupPhase::SoftwareReset:
        sendCommand(ST77XX_SLPOUT);
        startupPhase = StartupPhase::SleepOut;
        startupDeadline = now + 500;
        break;
    case StartupPhase::SleepOut:
        sendPanelConfiguration();
        sendCommand(ST77XX_NORON);
        startupPhase = StartupPhase::NormalOn;
        startupDeadline = now + 10;
        break;
    case StartupPhase::NormalOn:
        sendCommand(ST77XX_DISPON);
        startupPhase = StartupPhase::DisplayOn;
        startupDeadline = now + 100;
        break;
    case StartupPhase::DisplayOn:
        startupPhase = StartupPhase::Ready;
        break;
    case StartupPhase::Idle:
    case StartupPhase::Ready:
        break;
    }

    return startupPhase == StartupPhase::Ready;
}

bool CalibratedST7735::startupWorkWindowOpen() const
{
    return startupPhase == StartupPhase::SleepOut;
}

void CalibratedST7735::sendPanelConfiguration()
{
    // Adafruit command list: one opcode, argument count and payload per row.
    static const uint8_t commands[] = {
        17,
        ST7735_FRMCTR1, 3, 0x01, 0x2C, 0x2D,
        ST7735_FRMCTR2, 3, 0x01, 0x2C, 0x2D,
        ST7735_FRMCTR3, 6, 0x01, 0x2C, 0x2D, 0x01, 0x2C, 0x2D,
        ST7735_INVCTR, 1, 0x07,
        ST7735_PWCTR1, 3, 0xA2, 0x02, 0x84,
        ST7735_PWCTR2, 1, 0xC5,
        ST7735_PWCTR3, 2, 0x0A, 0x00,
        ST7735_PWCTR4, 2, 0x8A, 0x2A,
        ST7735_PWCTR5, 2, 0x8A, 0xEE,
        ST7735_VMCTR1, 1, 0x0E,
        ST77XX_INVOFF, 0,
        ST77XX_MADCTL, 1, 0xC0,
        ST77XX_COLMOD, 1, 0x05,
        ST77XX_CASET, 4, 0x00, 0x00, 0x00, 0x7F,
        ST77XX_RASET, 4, 0x00, 0x00, 0x00, 0x9F,
        ST7735_GMCTRP1, 16, 0x02, 0x1C, 0x07, 0x12, 0x37, 0x32, 0x29, 0x2D,
                            0x29, 0x25, 0x2B, 0x39, 0x00, 0x01, 0x03, 0x10,
        ST7735_GMCTRN1, 16, 0x03, 0x1D, 0x07, 0x06, 0x2E, 0x2C, 0x29, 0x2D,
                            0x2E, 0x2E, 0x37, 0x3F, 0x00, 0x00, 0x02, 0x10,
    };
    displayInit(commands);

#if !defined(C8_FIXED_PANEL) && !defined(PLATFORM_MCU_GD32F103CBT6)
    _width = ST7735_TFTWIDTH_128;
    _height = ST7735_TFTHEIGHT_160;
    rotation = 0;
    _colstart = 0;
    _rowstart = 0;
#endif
    _xstart = 0;
    _ystart = 0;
}
