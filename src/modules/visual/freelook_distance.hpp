#pragma once

#include "freelook.hpp"

#include <array>
#include <optional>

namespace opendrip {

using ViewPosition = std::array<double, 3>;

struct ViewRayQuery {
    void* context = nullptr;
    std::optional<ViewPosition> (*hit)(void*, const ViewPosition&, const ViewPosition&) = nullptr;
};

struct ViewDistances {
    double physical;
    double display;
};

class ViewOverrideDistance {
public:
    bool add_wheel(int32_t delta, bool enabled) noexcept;
    ViewDistances sample(const ViewPosition& eye, ViewRotation physical, ViewRotation display, float multiplier,
                         bool bypass_display_collision, ViewRayQuery query);
    void reset() noexcept { wheel_steps_ = 0; }

private:
    uint32_t wheel_steps_ = 0;
};

}
