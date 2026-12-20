#pragma once

#include <cmath>
#include <cstdint>
#include <limits>

namespace opendrip {

inline float mouse_sensitivity_step(float sensitivity) noexcept {
    const float scaled = sensitivity * 0.6f + 0.2f;
    return scaled * scaled * scaled * 8.0f;
}

inline std::int32_t truncate_int32(double value) noexcept {
    constexpr auto minimum = std::numeric_limits<std::int32_t>::min();
    constexpr auto maximum = std::numeric_limits<std::int32_t>::max();
    const double integral = std::trunc(value);
    return integral >= minimum && integral <= maximum ? static_cast<std::int32_t>(integral) : minimum;
}

inline float quantize_mouse_turn(double& pending, float step) noexcept {
    constexpr double angle_per_unit = 0.15;
    const double threshold = step * angle_per_unit;
    if (!(pending > threshold || pending < -threshold)) {
        return 0.0f;
    }
    const auto units = truncate_int32(pending / step / angle_per_unit);
    const float motion = static_cast<float>(units) * step;
    pending -= static_cast<float>(motion * angle_per_unit);
    return motion;
}

class TurnRandom {
public:
    explicit TurnRandom(std::uint32_t seed = 0) noexcept : xor_state_(seed) {}

    double sample() noexcept {
        linear_ = linear_ * 0x12bf507d + 0x12d687;
        xor_state_ ^= xor_state_ << 5;
        xor_state_ ^= xor_state_ >> 7;
        xor_state_ ^= xor_state_ << 22;
        const auto product = std::uint64_t{0xfffa2849} * product_low_ + product_high_;
        product_low_ = static_cast<std::uint32_t>(product);
        product_high_ = static_cast<std::uint32_t>(product >> 32);
        const std::uint32_t combined = linear_ + xor_state_ + product_low_;
        return combined * 0x1p-32;
    }

private:
    std::uint32_t linear_ = 123456789;
    std::uint32_t xor_state_;
    std::uint32_t product_low_ = 0x02937ba4;
    std::uint32_t product_high_ = 0x0063d771;
};

class TurnInterpolation {
public:
    TurnInterpolation(float minimum, float maximum, std::uint32_t seed = 0) noexcept
        : random_(seed), minimum_(minimum), maximum_(maximum) {}

    void initialize_segments(std::uint32_t seed) noexcept {
        TurnRandom initial(seed);
        rate_ = 1.0f / (0.5f * static_cast<float>(initial.sample()) + 0.5f);
        previous_ = static_cast<float>(initial.sample());
        next_ = static_cast<float>(initial.sample());
    }

    void range(float minimum, float maximum) noexcept {
        if (minimum_ != minimum || maximum_ != maximum) {
            minimum_ = minimum;
            maximum_ = maximum;
            progress_ = 1.0f;
            next_ = static_cast<float>(random_.sample());
        }
    }

    float advance(double elapsed) noexcept {
        progress_ += static_cast<float>(rate_ * elapsed);
        if (progress_ >= 1.0f) {
            const float period = 0.5f * static_cast<float>(random_.sample()) + 0.5f;
            rate_ = 1.0f / period;
            previous_ = next_;
            // The original loop keeps its twelfth draw if none reaches the separation threshold.
            for (int attempt = 0; attempt < 12; ++attempt) {
                next_ = static_cast<float>(random_.sample());
                if (std::abs(next_ - previous_) >= 0.2f) {
                    break;
                }
            }
            progress_ = 0.0f;
        }
        const float sample = (next_ - previous_) * progress_ + previous_;
        return static_cast<float>(static_cast<double>(maximum_ - minimum_) * sample + minimum_);
    }

private:
    TurnRandom random_;
    float minimum_;
    float maximum_;
    float progress_ = 0.0f;
    float rate_ = 1.0f;
    float previous_ = 0.0f;
    float next_ = 0.0f;
};

}
