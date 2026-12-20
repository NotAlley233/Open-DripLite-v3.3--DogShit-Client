#pragma once

#include "auto_clicker_cadence.hpp"

#include <array>
#include <cstdint>
#include <random>

namespace opendrip {

struct Module7RateSeeds {
    uint32_t draw = std::mt19937::default_seed;
    uint32_t steps = std::mt19937::default_seed;
    uint32_t height = std::mt19937::default_seed;
    uint32_t slope = std::mt19937::default_seed;
    uint32_t pivot = std::mt19937::default_seed;
    uint32_t refresh = std::mt19937::default_seed;
};

struct Module7SamplingSeeds {
    uint32_t unit = std::mt19937::default_seed;
    uint32_t hold_fraction = std::mt19937::default_seed;
    // Left release, right release, left press, right press.
    std::array<Module7RateSeeds, 4> rates{};
};

class Module7Sampling {
public:
    void seed();
    void seed(const Module7SamplingSeeds& seeds) noexcept;

    double unit() noexcept;
    double rate_mix(Module7Button button, bool pressed, uint64_t wall_millis) noexcept;
    double hold_fraction() noexcept;

private:
    struct RateBank {
        std::mt19937 draw;
        std::mt19937 steps;
        std::mt19937 height;
        std::mt19937 slope;
        std::mt19937 pivot;
        std::mt19937 refresh;
        uint64_t refresh_at = 0;
        double curve_steps = 0.0;
        double curve_height = 0.0;
        double curve_slope = 0.0;
        double curve_pivot = 0.0;
    };

    std::array<RateBank, 4> rates_{};
    std::mt19937 unit_;
    std::mt19937 hold_;
    double spare_hold_ = 0.0;
    bool has_spare_hold_ = false;
};

}
