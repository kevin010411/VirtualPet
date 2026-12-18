#ifndef CALIBRATED_ST7735_H
#define CALIBRATED_ST7735_H

#include <Adafruit_ST7735.h>

#if defined(C8_FIXED_PANEL) || defined(PLATFORM_MCU_GD32F103CBT6)
#include "platform/FixedPanel.h"
using PanelDriver = FixedPanel;
#else
using PanelDriver = Adafruit_ST7735;
#endif

class CalibratedST7735 final : public PanelDriver
{
public:
    CalibratedST7735(SPIClass *spiClass, int8_t cs, int8_t dc, int8_t rst);

    void setDisplayOffset(int8_t col, int8_t row);
    void beginStartup(unsigned long now);
    void beginWake();
    void waitUntilWritable();
    bool wakeDelayPending() const;
    unsigned long startupReadyAt() const { return startupDeadline; }
    bool startupDisplayOn() const { return startupPhase == StartupPhase::DisplayOn; }
    void startWrite() override;
    bool advanceStartup(unsigned long now);
    bool startupWorkWindowOpen() const;

private:
    enum class StartupPhase : uint8_t
    {
        Idle,
        SoftwareReset,
        SleepOut,
        NormalOn,
        DisplayOn,
        Ready
    };

    StartupPhase startupPhase = StartupPhase::Idle;
    unsigned long startupDeadline = 0;
    unsigned long wakeStartedUs = 0;
    bool waitingForWake = false;

    void sendPanelConfiguration();
};

#endif
