#include "auto_clicker_sampling.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace opendrip {
namespace {

struct Range {
    double low;
    double high;

    double sample(double unit) const noexcept {
        return unit * (high - low) + low;
    }
};

struct RateRanges {
    Range steps;
    Range slope;
    Range pivot;
};

constexpr Range height{0.19999999999999998, 0.4};
constexpr std::array<RateRanges, 4> ranges{{
    {{18.0, 22.0}, {2.3, 2.7}, height},
    {{15.0, 25.0}, {0.5, 4.5}, height},
    {{18.0, 22.0}, {2.3, 2.7}, height},
    {{17.5, 22.5}, {2.0, 3.0}, {0.1, 0.30000000000000004}},
}};

double draw_unit(std::mt19937& engine) noexcept {
    const double low = static_cast<double>(engine());
    const double high = static_cast<double>(engine());
    return (high * 0x1p32 + low) * 0x1p-64;
}

}

void Module7Sampling::seed() {
    std::random_device entropy;
    Module7SamplingSeeds seeds;
    for (auto& bank : seeds.rates) {
        bank = {entropy(), entropy(), entropy(), entropy(), entropy(), entropy()};
    }
    seeds.hold_fraction = entropy();
    seeds.unit = entropy();
    seed(seeds);
}

void Module7Sampling::seed(const Module7SamplingSeeds& seeds) noexcept {
    unit_.seed(seeds.unit);
    hold_.seed(seeds.hold_fraction);
    has_spare_hold_ = false;
    for (std::size_t index = 0; index < rates_.size(); ++index) {
        auto& bank = rates_[index];
        const auto& initial = seeds.rates[index];
        bank.draw.seed(initial.draw);
        bank.steps.seed(initial.steps);
        bank.height.seed(initial.height);
        bank.slope.seed(initial.slope);
        bank.pivot.seed(initial.pivot);
        bank.refresh.seed(initial.refresh);
        bank.refresh_at = 0;
    }
}

double Module7Sampling::unit() noexcept {
    return draw_unit(unit_);
}

double Module7Sampling::rate_mix(Module7Button button, bool pressed, uint64_t wall_millis) noexcept {
    const std::size_t index = static_cast<std::size_t>(button) + (pressed ? 2 : 0);
    auto& bank = rates_[index];
    if (wall_millis >= bank.refresh_at) {
        const auto& parameters = ranges[index];
        const auto life = static_cast<uint64_t>(Range{25.0, 40.0}.sample(draw_unit(bank.refresh)) * 1000.0);
        bank.refresh_at = wall_millis + life;
        bank.curve_steps = parameters.steps.sample(draw_unit(bank.steps));
        bank.curve_height = height.sample(draw_unit(bank.height));
        bank.curve_slope = parameters.slope.sample(draw_unit(bank.slope));
        bank.curve_pivot = parameters.pivot.sample(draw_unit(bank.pivot));
    }

    double mixed;
    do {
        const double draw = Range{0.0, 1.01}.sample(draw_unit(bank.draw));
        const double quantized = std::floor(bank.curve_steps * draw) / bank.curve_steps;
        const double numerator = (quantized - 1.0) * -quantized;
        const double denominator = bank.curve_height - (std::min(bank.curve_pivot, draw) - bank.curve_pivot)
            * bank.curve_slope;
        mixed = std::min(1.0, numerator / denominator);
    } while (mixed <= 0.01);
    return mixed;
}

double Module7Sampling::hold_fraction() noexcept {
    if (has_spare_hold_) {
        has_spare_hold_ = false;
        return spare_hold_ * 0.2 + 0.5;
    }

    double x;
    double y;
    double radius;
    do {
        const double first = draw_unit(hold_);
        const double second = draw_unit(hold_);
        x = first + first - 1.0;
        y = second + second - 1.0;
        radius = x * x + y * y;
    } while (radius > 1.0 || radius == 0.0);
    // Round the extended-precision logarithm before calculating the polar factor.
    const double log_radius = static_cast<double>(std::log(static_cast<long double>(radius)));
    const double magnitude = std::sqrt(log_radius * -2.0 / radius);
    spare_hold_ = y * magnitude;
    has_spare_hold_ = true;
    return (x * magnitude) * 0.2 + 0.5;
}

}
