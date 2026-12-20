#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace opendrip {

struct HudPanelBodyLine {
    std::string text;
    float width = 0;
};

using HudPanelMeasure = std::function<float(std::string_view, float)>;

// The first line limit excludes the title advance. The measure takes a byte
// string and the requested font size, including sizes from native split probes.
std::vector<HudPanelBodyLine> wrap_hud_panel_body(std::string_view body, float first_line_width,
                                                 float continuation_width, float body_size,
                                                 const HudPanelMeasure& measure);

}
