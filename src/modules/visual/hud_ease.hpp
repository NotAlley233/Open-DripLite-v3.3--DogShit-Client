#pragma once

#include <cmath>
#include <cstdint>

namespace opendrip {

inline float hud_ease(uint64_t elapsed_ms, uint64_t duration_ms) {
    const float t = static_cast<float>(elapsed_ms) / static_cast<float>(duration_ms);
    if (t < 0.5f) {
        return ((4.0f * t) * t) * t;
    }
    const float remainder = 2.0f - (t + t);
    return static_cast<float>(std::pow(static_cast<double>(remainder), 3.0)) * -0.5f + 1.0f;
}

inline float hud_sine_wave(uint64_t wall_millis, double period_ms) {
    constexpr double turn = 6.283185307179586;
    const double time = static_cast<double>(wall_millis);
    const double phase = (time - std::floor(time / period_ms) * period_ms) / period_ms;
    return static_cast<float>(std::sin(phase * turn) * 0.5 + 0.5);
}

}
