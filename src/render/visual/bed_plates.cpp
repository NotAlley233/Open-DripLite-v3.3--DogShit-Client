#include "bed_plates.hpp"

#include "../../modules/visual/hud_font_metrics.hpp"
#include "equipment_icons.hpp"
#include "hud_gl_internal.hpp"
#include "../rectangles.hpp"

#include <windows.h>
#include <GL/gl.h>

#include <cmath>
#include <utility>

namespace opendrip {
namespace {

constexpr float material_font_base_size = 12.0f;

OpenDripHudColor color(const std::array<float, 4>& rgba) {
    return {rgba[0], rgba[1], rgba[2], rgba[3]};
}

void append_caption(HudElementGlyphs& foreground, std::optional<BedLabelLayoutText>& caption,
                    bool shadow, bool batched) {
    if (!caption || caption->text.empty()) {
        return;
    }
    // Reserve the native batch slots using a clipped glyph with finite coordinates.
    if (batched && (!std::isfinite(caption->x) || !std::isfinite(caption->y))) {
        caption->x = caption->y = 0.0f;
        caption->argb &= 0x00ffffffU;
    }
    foreground.captions.push_back({std::move(caption->text), caption->x, caption->y, caption->size,
                                   caption->argb, shadow});
}

}

bool draw_hud_bed_labels(OpenDripHudGl& renderer, const HudBedLabels& labels,
                         float pixel_width, float pixel_height, bool alternate_background, bool legacy,
                         HudElementGlyphs& foreground) {
    set_world_blend_enabled(true);
    set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    auto view = *labels.view;
    view.width = pixel_width * 0.5f;
    view.height = pixel_height * 0.5f;
    constexpr float glyph_width = (11.0f / material_font_base_size) * equipment_icons::tile_size;
    constexpr float glyph_line_height = (9.0f * equipment_icons::tile_size) / material_font_base_size;
    const BedLabelLayoutOptions options{labels.show_distance, alternate_background, labels.unprotected_text};
    const BedLabelLayoutMetrics metrics{glyph_width, glyph_line_height, hud_text_line_height(9.0f),
                                        hud_text_width};
    RectangleBatch backgrounds;
    const bool batched = hud_gl_uses_batched_text(renderer);
    bool materials_submitted = false;
    for (const auto& label : labels.world.labels()) {
        auto layout = layout_bed_label(label, view, options, metrics);
        if (!layout) {
            continue;
        }
        if (!layout->materials.empty() && !materials_submitted) {
            hud_gl_prepare_equipment_atlas(renderer);
            materials_submitted = true;
        }
        append_caption(foreground, layout->distance, true, batched);
        append_caption(foreground, layout->unprotected, false, batched);
        const auto& box = layout->background;
        if (std::isfinite(box.x) && std::isfinite(box.y)) {
            backgrounds.add({box.x, box.y, box.width, box.height, box.radius, 1, 1, 0}, pixel_width, pixel_height,
                            color(box.rgba), color(box.outline_rgba), box.outline_width);
        }
        for (const auto& glyph : layout->materials) {
            if (!batched || foreground.icons.size() == hud_equipment_capacity) {
                break;
            }
            // The fragment shader discards zero alpha after the glyph takes its slot.
            const bool finite = std::isfinite(glyph.x) && std::isfinite(glyph.y);
            foreground.icons.push_back({finite ? glyph.x : 0.0f, finite ? glyph.y : 0.0f,
                                        glyph.size, finite ? glyph.argb : 0U, glyph.glyph});
        }
    }
    const auto projection = hud_pixel_projection(view.width, view.height);
    constexpr double identity[]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    // Native immediate captions leave GL_ONE active for the background batch.
    const bool straight_alpha = batched || foreground.captions.empty();
    if (!batched) {
        if (!hud_gl_draw_element_captions(renderer, foreground.captions, projection.data(), legacy)) {
            return false;
        }
        foreground.captions.clear();
    }
    return hud_gl_draw_label(renderer, backgrounds, projection.data(), identity, 0.2f, straight_alpha,
                             HudRaster::window_frame);
}

}
