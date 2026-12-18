#pragma once
#include <SdFat.h>

#if defined(STM32F103xB) && defined(ENABLE_DEDICATED_SPI) && ENABLE_DEDICATED_SPI
class SdFrameReadSession
{
public:
    explicit SdFrameReadSession(SdFat *sd)
    {
        if (sd && sd->hasDedicatedSpi() && !sd->isDedicatedSpi() &&
            sd->setDedicatedSpi(true))
            storage = sd;
    }

    ~SdFrameReadSession() { finish(); }

    bool finish()
    {
        if (!storage)
            return true;
        SdFat *sd = storage;
        storage = nullptr;
        if (sd->setDedicatedSpi(false))
            return true;
        // Even a failed read stop releases the bus. Restore the previous SPI mode.
        sd->setDedicatedSpi(false);
        return false;
    }

private:
    SdFat *storage = nullptr;
};
#endif
