#pragma once

#include "reach_history.hpp"

namespace opendrip {

// Each column-major transform maps the unit cube to one camera-relative history segment.
std::vector<std::array<double, 16>> layout_reach_history(const std::vector<ReachHistoryPoint>& history,
                                                        const ReachHistoryPoint& origin, float body_height);

}
