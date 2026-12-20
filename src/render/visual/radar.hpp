#pragma once

#include <opendrip/hud.h>

struct OpenDripJvmHudSettingsV1;

namespace opendrip {

struct HudRadar;

bool draw_hud_radar(OpenDripHudGl& renderer, const HudRadar& radar, const OpenDripJvmHudSettingsV1& hud,
                    float line_height, float half_width, float half_height, const double* projection,
                    bool has_top_row, bool legacy_lines);

}
