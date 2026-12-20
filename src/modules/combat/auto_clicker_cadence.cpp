#include "auto_clicker_cadence.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>

namespace opendrip {
namespace {

float bounded_float(double value, float minimum, float maximum) {
    const auto rounded = static_cast<float>(value);
    return std::min(rounded > minimum ? rounded : minimum, maximum);
}

uint64_t interval_millis(float fraction, float rate) {
    const float delay = fraction * 1000.0f / rate;
    const double duration = delay < 1.0f ? 1.0f : delay;
    return duration >= 0.0 && duration < 0x1p64 ? static_cast<uint64_t>(duration) : uint64_t{1} << 63;
}

float draw_hold_fraction(Module7Button button, const Module7CadenceSources& sources) {
    double fraction = sources.hold_fraction(sources.context);
    double limit = std::max(fraction, 0.01);
    int attempts = 0;
    do {
        fraction = sources.hold_fraction(sources.context);
        if (++attempts == 50) {
            limit = std::clamp(limit * 0.8, 0.1, 1.0);
            attempts = 0;
        }
    } while (limit >= fraction);
    const double scale = button == Module7Button::left ? static_cast<double>(0.85f) : static_cast<double>(0.15f);
    return static_cast<float>(fraction * scale) + 0.05f;
}

}

void Module7Cadence::reschedule(Module7Button button, bool pressed, float rate, const Module7CadenceOptions& options,
                               const Module7CadenceInputs& inputs, const Module7CadenceSources& sources) {
    auto& interval = intervals[static_cast<std::size_t>(button)];
    const auto unit = [&sources] { return sources.unit(sources.context); };
    const bool left = button == Module7Button::left;

    if (!pressed || interval.rate == 0.0f) {
        const double below = unit() * static_cast<double>(0.8f) + static_cast<double>(1.3f);
        const double above = unit() * static_cast<double>(0.6f) + 2.0;
        if (left && !inputs.container_open && options.mode != 1) {
            if (!short_release_phase) {
                if (restart_chance[inputs.nearby] >= unit()) {
                    slow_run = (inputs.nearby ? static_cast<double>(0.2f) : static_cast<double>(0.4f)) >= unit();
                    remaining = std::clamp(static_cast<int32_t>(2.0 * unit() + 1.0), 1, 3);
                    restart_chance[1] = bounded_float(unit() * static_cast<double>(0.02f) + 0.01f, 0.01f, 0.03f);
                    restart_chance[0] = bounded_float(unit() * static_cast<double>(0.05f) + 0.05f, 0.05f, 0.10f);
                    last_run_nearby = inputs.nearby;
                }
                const int32_t previous = remaining;
                remaining = previous == (std::numeric_limits<int32_t>::min)()
                    ? (std::numeric_limits<int32_t>::max)() : previous - 1;
                if (previous <= 0 && (options.mode == 2 || !inputs.target_hurt)) {
                    if (!inputs.nearby) {
                        rate += static_cast<float>(unit() * -0.25 * rate);
                    }
                } else if (slow_run || (options.mode != 2 && inputs.target_hurt)) {
                    rate /= bounded_float(unit() * 0.19999992847442627 + 1.6f, 1.6f, 1.8f);
                } else {
                    rate /= bounded_float(unit() * 0.20000004768371582 + 1.3f, 1.3f, 1.5f);
                }
            }
            if (options.mode == 2 && !inputs.attack_delay_gate) {
                rate /= bounded_float(unit() * 0.5 + 1.7f, 1.7f, 2.2f);
            }
        }
        const double low = static_cast<double>(rate) - below;
        const double high = static_cast<double>(rate) + above;
        interval.rate = static_cast<float>((high - low) * sources.rate_mix(sources.context, button, pressed) + low);
        if (!pressed) {
            interval.hold_fraction = draw_hold_fraction(button, sources);
        }
    }

    const bool alternate_release = left && !pressed && options.short_release;
    if (alternate_release) {
        interval.delay = short_release_phase ? 20 : interval_millis(1.0f - interval.hold_fraction, interval.rate);
    } else {
        const float fraction = pressed ? interval.hold_fraction : 1.0f - interval.hold_fraction;
        interval.delay = interval_millis(fraction, interval.rate);
    }
    interval.start = sources.millis(sources.context);
    if (alternate_release) {
        short_release_phase = !short_release_phase;
    }
}

}
