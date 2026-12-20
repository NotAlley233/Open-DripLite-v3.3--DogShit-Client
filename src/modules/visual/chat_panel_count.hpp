#pragma once

#include <opendrip/hud.h>

#include <optional>

namespace opendrip {

inline constexpr float hud_panel_count_text_size = 7.0f;
inline constexpr uint32_t hud_panel_count_label_argb = 0xffeeeeeeU;
inline constexpr uint32_t hud_panel_count_marker_argb = 0xff33ff33U;

struct HudPanelCountMetrics {
    float panel_scale;
    float text_scale;
    float viewport_width;
    float viewport_height;
    float text_width;
    float marker_width;
    float line_height;
    int32_t anchor;
};

struct HudPanelCountLayout {
    OpenDripHudRow mask{};
    float text_x = 0;
    float marker_x = 0;
    float text_y = 0;
    bool high_text_scale = false;
    bool visible = false;
    bool clear_left_offset = false;
};

// Supply a positive panel scale and viewport dimensions in logical HUD units.
HudPanelCountLayout layout_hud_panel_count(bool panel_open, std::optional<int32_t> count,
                                          const HudPanelCountMetrics& metrics);

}
