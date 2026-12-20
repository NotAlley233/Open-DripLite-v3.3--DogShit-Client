#pragma once

#include <cstdint>
#include <cstring>
#include <optional>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace opendrip {

struct PerformanceCounter {
    int64_t ticks;
    int64_t frequency;

    double seconds() const noexcept {
        return static_cast<double>(ticks) / static_cast<double>(frequency);
    }

    uint64_t nanoseconds() const noexcept {
        constexpr uint64_t scale = 1'000'000'000;
        const auto whole = static_cast<uint64_t>(ticks / frequency) * scale;
        const auto scaled_remainder = static_cast<uint64_t>(ticks % frequency) * scale;
        int64_t signed_remainder;
        std::memcpy(&signed_remainder, &scaled_remainder, sizeof(signed_remainder));
        return whole + static_cast<uint64_t>(signed_remainder / frequency);
    }
};

inline int64_t read_performance_counter_frequency() noexcept {
    LARGE_INTEGER frequency{};
    return QueryPerformanceFrequency(&frequency) ? frequency.QuadPart : int64_t{0};
}

inline std::optional<int64_t> read_performance_counter_ticks() noexcept {
    LARGE_INTEGER counter{};
    if (!QueryPerformanceCounter(&counter)) {
        return std::nullopt;
    }
    return counter.QuadPart;
}

inline std::optional<PerformanceCounter> read_performance_counter() noexcept {
    static const int64_t frequency = read_performance_counter_frequency();
    const auto ticks = frequency > 0 ? read_performance_counter_ticks() : std::nullopt;
    return ticks ? std::optional{PerformanceCounter{*ticks, frequency}} : std::nullopt;
}

inline uint64_t performance_millis() noexcept {
    const auto counter = read_performance_counter();
    return counter ? static_cast<uint64_t>(counter->seconds() * 1000.0) : 0;
}

}
