#pragma once

#include <cmath>
#include <cstdint>
#include <optional>

namespace opendrip {

class HudLayoutSize {
public:
    bool observe_tick(std::optional<int32_t> tick) noexcept {
        const bool reset = !tick || tick != tick_;
        tick_ = tick;
        if (reset) {
            invalidate();
        }
        return reset;
    }

    void invalidate() noexcept {
        width_.reset();
        height_.reset();
    }

    template <typename ReadDimension>
    std::optional<float> dimension(bool width, float scale, const ReadDimension& read) {
        auto& cached = width ? width_ : height_;
        const float divisor = scale + scale;
        if (!cached && divisor > 0.0f && std::isfinite(divisor)) {
            const float logical = static_cast<float>(read(width)) / divisor;
            if (std::isfinite(logical)) {
                cached = logical;
            }
        }
        return cached;
    }

    template <typename ReadDimension>
    std::optional<float> refresh_rounded_list_width(bool visible, float list_height, float scale,
                                                    const ReadDimension& read) {
        if (visible && list_height > 0.0f) {
            return dimension(true, scale, read);
        }
        return std::nullopt;
    }

private:
    std::optional<int32_t> tick_;
    std::optional<float> width_;
    std::optional<float> height_;
};

}
