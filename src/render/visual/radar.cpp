#include "radar.hpp"

#include "../../modules/visual/radar.hpp"
#include "hud_gl_internal.hpp"

#include <cmath>
#include <vector>

namespace opendrip {

bool draw_hud_radar(OpenDripHudGl& renderer, const HudRadar& radar, const OpenDripJvmHudSettingsV1& hud,
                    float line_height, float half_width, float half_height, const double* projection,
                    bool has_top_row, bool legacy_lines) {
    constexpr float radar_width = 100.0f;
    constexpr float radar_height = 75.0f;
    constexpr float left = 5.0f;
    const float scale = radar.settings.scale;
    const float width = half_width / scale;
    const float height = half_height / scale;
    const float top = has_top_row ? (line_height + 5.0f + (hud.rounded ? 5.0f : 0.0f)) * hud.scale + 5.0f : 5.0f;
    const float radius = (line_height + 10.0f) / 3.0f / scale;
    if (!std::isfinite(width) || !std::isfinite(height) || !std::isfinite(top / scale) || !std::isfinite(radius)) {
        return true;
    }

    const std::array<float, 4> corner_radii{radius, radius, radius, radius};
    const HudImmediateRectangle background{left / scale, top / scale, radar_width, radar_height,
                                           corner_radii, {1, 1, 1, 1}};
    const OpenDripHudMaskV1 mask{sizeof(mask), 1, width, height, nullptr, 0,
                                {scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
    if (hud_gl_draw_background(&renderer, &mask, projection, hud.mode, hud.effects,
                               HudBlendEquation::inherit, HudScissor::inherit, true, nullptr,
                               &background, HudRaster::window_frame) != OPENDRIP_OK) {
        return false;
    }

    const double model[]{scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, 1, 0, left, top, 0, 1};
    const HudImmediateRectangle outline{0, 0, radar_width, radar_height, corner_radii,
                                        {}, {0.33f, 0.33f, 0.33f, 0.5f}, 2.0f / scale};
    if (!hud_gl_draw_immediate_rectangles(renderer, &outline, 1, projection, model) ||
        !hud_gl_draw_line_pair(renderer, {1, 37.5f, 98, 0}, {50, 1, 0, 73},
                               {0.2f, 0.2f, 0.2f, 0.5f}, projection, model, legacy_lines)) {
        return false;
    }

    const float marker_radius = 2.0f / scale;
    const float marker_size = 4.0f / scale;
    std::vector<HudImmediateRectangle> markers;
    markers.reserve(radar.points.size() + 1);
    const auto add_marker = [&](HudRadarMarker center, const OpenDripHudColor& color) {
        // A negative local center can become visible after the radar's model translation.
        markers.push_back({center.x - marker_radius, center.y - marker_radius,
                           marker_size, marker_size, {marker_radius, marker_radius, marker_radius, marker_radius},
                           color});
    };
    add_marker({radar_width * 0.5f, radar_height * 0.5f}, {hud.accent_red, hud.accent_green, hud.accent_blue, 1.0f});
    for (const auto& point : radar.points) {
        if (const auto center = project_hud_radar_point(point, *radar.view, radar.settings.radius, scale)) {
            add_marker(*center, {point.red, point.green, point.blue, 1.0f});
        }
    }
    return hud_gl_draw_immediate_rectangles(renderer, markers.data(), markers.size(), projection, model);
}

}
