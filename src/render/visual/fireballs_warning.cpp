#include "fireballs_warning.hpp"

#include "../../modules/visual/fireballs_warning.hpp"
#include "../../modules/visual/hud_font_metrics.hpp"
#include "hud_gl_internal.hpp"

#include <windows.h>
#include <GL/gl.h>

namespace opendrip {

bool draw_fireball_warning(OpenDripHudGl& renderer, const FireballWarning& warning,
                           int width, int height, uint64_t now_ms, bool& active_color, HudFontState& font) {
    if (width < 5 || height < 5) {
        return true;
    }
    if (warning.has_view) {
        set_world_blend_enabled(true);
        set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
    const float half_width = static_cast<float>(width) * 0.5f;
    const float half_height = static_cast<float>(height) * 0.5f;
    const auto layout = layout_fireball_warning(warning, half_width, half_height, now_ms);
    if (warning.has_view && (warning.camera || warning.entities.empty())) {
        active_color = layout.active;
    }
    const auto projection = hud_pixel_projection(half_width, half_height);
    if (!hud_gl_draw_arrows(renderer, layout.arrows, projection.data())) {
        return false;
    }
    if (!layout.active || !warning.settings.show_text || warning.label.empty()) {
        return true;
    }

    constexpr float size = 14.0f;
    const float x = half_width * 0.5f - hud_text_width(warning.label, size) * 0.5f;
    const float y = (half_height / 3.0f) * 2.0f + 25.0f + 5.0f;
    const auto red = static_cast<uint32_t>(layout.pulse * 255.0f);
    const OpenDripHudText caption{warning.label.c_str(), x, y, size, 0xff000000U | (red << 16)};
    font = {true, true};
    return hud_gl_draw_font_text(renderer, caption, projection.data(), 1.0f, {true, true, 0.1f});
}

}
