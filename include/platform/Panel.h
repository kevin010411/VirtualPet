#pragma once

#if defined(C8_FIXED_PANEL) || defined(PLATFORM_MCU_GD32F103CBT6)
#include "platform/CalibratedST7735.h"
using Panel = CalibratedST7735;
inline bool panelTransferOk(const Panel &panel) { return panel.transferOk(); }
#else
#include <Adafruit_ST7735.h>
using Panel = Adafruit_ST7735;
inline bool panelTransferOk(const Panel &) { return true; }
#endif
