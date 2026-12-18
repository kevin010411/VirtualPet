#pragma once

#include "platform/Panel.h"
#include <SdFat.h>

void runSdBenchmark(SdFat &sd, Panel &display, uint32_t initUs);
