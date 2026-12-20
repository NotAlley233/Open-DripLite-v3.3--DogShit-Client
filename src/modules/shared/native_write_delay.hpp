#pragma once

#include <cstdint>

namespace opendrip {

enum class NativeWriteMode { timed = 0, hold = 1, pass = 2 };

struct NativeWriteDelay {
    NativeWriteMode mode = NativeWriteMode::timed;
    int32_t millis = 0;
};

}
