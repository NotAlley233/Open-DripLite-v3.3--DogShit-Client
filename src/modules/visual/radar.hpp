#pragma once

#include <opendrip/jvm.h>

#include <optional>
#include <vector>

namespace opendrip {

struct HudRadarPosition {
    double x, y, z;
};

struct HudRadarPoint {
    HudRadarPosition current, previous;
    float red, green, blue;
};

struct HudRadarView {
    HudRadarPosition position;
    float yaw, partial;
};

struct HudRadar {
    OpenDripJvmHudRadarV1 settings{};
    std::optional<HudRadarView> view;
    std::vector<HudRadarPoint> points;
};

struct HudRadarMarker {
    float x, y;
};

std::optional<HudRadarMarker> project_hud_radar_point(const HudRadarPoint& point, const HudRadarView& view,
                                                     int32_t radius, float scale) noexcept;

}
