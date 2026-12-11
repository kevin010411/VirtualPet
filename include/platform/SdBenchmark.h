#pragma once

#include <Adafruit_ST7735.h>
#include <SdFat.h>

void runSdBenchmark(SdFat &sd, Adafruit_ST7735 &display, uint32_t initUs);
