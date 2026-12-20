#include "reach_range.hpp"

namespace opendrip {

void ReachRange::on_phase1(uint64_t now_millis, bool frame_available, bool enabled,
                            float minimum, float maximum) noexcept {
    if (!frame_available || !enabled) {
        disable();
        return;
    }
    if (last_sample_millis_ + 1000 >= now_millis) {
        return;
    }

    const float width = maximum - minimum;
    const double low = static_cast<double>(engine_());
    const double high = static_cast<double>(engine_());
    const double unit = (high * 0x1p32 + low) * 0x1p-64;
    const auto sample = static_cast<float>(static_cast<double>(width) * unit + static_cast<double>(minimum));
    // MAXSS and MINSS select the second operand on an unordered comparison or a tie.
    const float bounded_below = sample > minimum ? sample : minimum;
    sampled_range_ = bounded_below < maximum ? bounded_below : maximum;
    published_range_ = sampled_range_;
    last_sample_millis_ = now_millis;
}

}
