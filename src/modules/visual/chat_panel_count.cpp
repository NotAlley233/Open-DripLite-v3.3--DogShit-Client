#include "chat_panel_count.hpp"

namespace opendrip {

HudPanelCountLayout layout_hud_panel_count(bool panel_open, std::optional<int32_t> count,
                                          const HudPanelCountMetrics& metrics) {
    HudPanelCountLayout result;
    if (!panel_open || !count) {
        return result;
    }
    if (*count <= 0) {
        result.clear_left_offset = true;
        return result;
    }

    constexpr float inset = 5.0f;
    constexpr float text_gap = 2.5f;
    const float margin = inset / metrics.panel_scale;
    const float margin_offset = -margin - margin;
    const float panel_width = 300.0f + margin_offset;
    const float panel_height = margin_offset + 200.0f;
    const float panel_x = metrics.anchor == 1 ? (metrics.viewport_width - panel_width) - margin : margin;
    const float panel_y = (metrics.viewport_height - panel_height) - margin;
    const float width = ((metrics.marker_width + metrics.text_width) + text_gap) + inset;
    const float line = metrics.line_height;
    float x = ((panel_width + panel_x) - width) - inset;
    if (metrics.anchor == 0) {
        x += 10.0f;
    }

    result.mask = {x, panel_y - line * 0.5f, width, line, line / 3.0f, 1, 0, 0};
    result.text_x = inset;
    result.marker_x = (metrics.text_width + text_gap) + inset;
    result.text_y = ((-1.0f + line) - line) * 0.5f;
    result.high_text_scale = metrics.text_scale >= 1.25f;
    result.visible = true;
    return result;
}

}
