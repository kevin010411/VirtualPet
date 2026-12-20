#pragma once
#include <stdint.h>

namespace Recovery {
enum class Request : uint8_t { Normal, Safe, Separate };
Request begin();
void progress();
bool mount();
void service(bool mounted, bool redraw);
}
