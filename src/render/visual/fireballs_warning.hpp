#pragma once

#include <opendrip/hud.h>

namespace opendrip {

struct FireballWarning;
struct HudFontState;

bool draw_fireball_warning(OpenDripHudGl& renderer, const FireballWarning& warning,
                           int width, int height, uint64_t now_ms, bool& active_color, HudFontState& font);

}
