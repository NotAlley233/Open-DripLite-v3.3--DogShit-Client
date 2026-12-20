#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace opendrip {

struct WorldGlyphGlintPhases {
    float time1;
    float time2;
};

inline constexpr WorldGlyphGlintPhases world_glyph_glint_phases(std::uint64_t filetime_ticks) noexcept {
    constexpr std::uint64_t unix_epoch_ticks = 116'444'736'000'000'000;
    constexpr std::uint64_t ticks_per_millisecond = 10'000;
    const auto milliseconds = filetime_ticks >= unix_epoch_ticks
        ? static_cast<std::int64_t>((filetime_ticks - unix_epoch_ticks) / ticks_per_millisecond)
        : -static_cast<std::int64_t>((unix_epoch_ticks - filetime_ticks) / ticks_per_millisecond);
    return {
        static_cast<float>(milliseconds % 3000) / 3000.f,
        static_cast<float>(milliseconds % 4873) / 4873.f,
    };
}

inline constexpr int world_glyph_glint_width = 64;
inline constexpr int world_glyph_glint_height = 64;

// Original 64x64 RGBA8 glint atlas captured from the running Drip 1.8.9
// instance (descriptor +0x30, 2026-12-15). Every row repeats the same
// 64-pixel horizontal grayscale strip.
#include "world_glyph_glint_pixels.inc"

}
