#pragma once

#include "common/AppProfile.h"

#if HAS_DEBUG_DISPLAY
class DebugDisplay {
public:
    virtual ~DebugDisplay() = default;

    virtual void showMessage(const char *title, const char *detail) = 0;
};
#endif
