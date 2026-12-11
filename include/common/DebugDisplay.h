#ifndef DEBUG_DISPLAY_H
#define DEBUG_DISPLAY_H

#include "common/AppProfile.h"

#if ENABLE_STARTUP_ERROR_DETAIL || ENABLE_ASSET_ERROR_DETAIL || ENABLE_SAVE_STATUS_DISPLAY
class DebugDisplay
{
public:
    virtual ~DebugDisplay() = default;

    virtual void showMessage(const char *title, const char *detail) = 0;
};
#endif

#endif // DEBUG_DISPLAY_H
