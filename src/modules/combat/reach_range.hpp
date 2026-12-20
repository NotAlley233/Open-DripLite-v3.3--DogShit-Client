#pragma once

#include <cstdint>
#include <random>

namespace opendrip {

class ReachRange {
public:
    // Constructor 0x45e70 writes 3.0f to both +0xaf8 and +0xb08.
    static constexpr float default_range = 3.0f;

    void seed(uint32_t value) noexcept { engine_.seed(value); }
    void on_phase1(uint64_t now_millis, bool frame_available, bool enabled, float minimum, float maximum) noexcept;
    void disable() noexcept { published_range_ = default_range; }
    float published_range() const noexcept { return published_range_; }
    float sampled_range() const noexcept { return sampled_range_; }

private:
    uint64_t last_sample_millis_ = 0;
    float sampled_range_ = default_range;
    float published_range_ = default_range;
    std::mt19937 engine_;
};

}
