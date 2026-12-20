#pragma once

#include <array>

namespace opendrip {

struct TrajectoryPath;

struct TrajectoryLinePalette {
    std::array<float, 3> base;
    std::array<float, 3> distant;
    std::array<float, 3> charging;
    std::array<float, 3> entity;
};

struct TrajectoryLineColor {
    std::array<float, 3> rgb;
    float alpha = 1.0f;
    float distance = -1.0f;
};

// The distance and hit come from the phase 2 cache. Phase 14 can replay its geometry.
TrajectoryLineColor trajectory_line_color(const TrajectoryPath& cached,
                                          const TrajectoryLinePalette& palette,
                                          float bow_strength, bool show_entity);

}
