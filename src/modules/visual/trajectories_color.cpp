#include "trajectories_color.hpp"

#include "trajectories.hpp"

#include <cmath>

namespace opendrip {

TrajectoryLineColor trajectory_line_color(const TrajectoryPath& cached,
                                          const TrajectoryLinePalette& palette,
                                          float bow_strength, bool show_entity) {
    const bool entity_style = show_entity && cached.hit && cached.hit->entity_position &&
                              *cached.hit->entity_position != trajectory_missing_hit;
    if (entity_style && bow_strength != 0.0f) {
        return {palette.entity};
    }

    TrajectoryLineColor color{palette.base};
    if (cached.points.size() < 2) {
        return color;
    }
    if (bow_strength != -1.0f) {
        constexpr double pi = 3.141592653589793;
        const double angle = (static_cast<double>(bow_strength) * pi) * 0.5;
        const float alpha = static_cast<float>(1.0 - std::cos(angle)) + 0.15f;
        return {palette.charging, alpha > 1.0f ? 1.0f : alpha};
    }
    if (palette.distant != palette.base) {
        const auto& first = cached.points.front().position;
        const auto& last = cached.points.back().position;
        const double dx = last[0] - first[0];
        const double dy = last[1] - first[1];
        const double dz = last[2] - first[2];
        color.distance = static_cast<float>(std::sqrt(dz * dz + (dy * dy + dx * dx)));
    }
    return color;
}

}
