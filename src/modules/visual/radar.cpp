#include "radar.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {

std::optional<HudRadarMarker> project_hud_radar_point(const HudRadarPoint& point, const HudRadarView& view,
                                                     int32_t radius, float scale) noexcept {
    const auto interpolate = [partial = static_cast<double>(view.partial)](double current, double previous) {
        return previous + (current - previous) * partial;
    };
    const double dx = interpolate(point.current.x, point.previous.x) - view.position.x;
    const double dy = interpolate(point.current.y, point.previous.y) - view.position.y;
    const double dz = interpolate(point.current.z, point.previous.z) - view.position.z;
    const float limit = static_cast<float>(radius * radius);
    if (!(dx * dx + dy * dy + dz * dz < limit)) {
        return std::nullopt;
    }
    constexpr float radians_per_degree = 0.017453292519943295f;
    const float angle = (view.yaw + 180.0f) * radians_per_degree;
    if (!std::isfinite(angle)) {
        return std::nullopt;
    }
    const float sine = std::sin(angle);
    const float cosine = std::cos(angle);
    const float horizontal = static_cast<float>(dx);
    const float depth = static_cast<float>(dz);
    const float rotated_x = depth * sine + horizontal * cosine;
    const float rotated_y = depth * cosine - horizontal * sine;
    const float span = static_cast<float>(radius);
    const float x = static_cast<float>(50.0 + static_cast<double>(rotated_x) / (span / 50.0f));
    const float y = static_cast<float>(37.5 + static_cast<double>(rotated_y) / (span / 37.5f));
    const float margin = 5.0f / scale;
    return HudRadarMarker{std::min(std::max(margin, x), 100.0f - margin),
                          std::min(std::max(margin, y), 75.0f - margin)};
}

}
