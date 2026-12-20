#include "hud_header.hpp"

#include "hud_font_metrics.hpp"

namespace opendrip {

HudHeaderLayout layout_hud_header(const HudHeaderMetrics& metrics, bool rounded) {
    HudHeaderLayout result;
    const float height = rounded ? metrics.title_line_height + 5.0f : metrics.title_line_height;
    const float radius = height / 3.0f;
    const float text_y = ((height - 1.0f) - metrics.title_line_height) * 0.5f;
    if (metrics.badge_width) {
        float width = (*metrics.badge_width + 0.5f) + 2.0f;
        if (rounded) {
            width += 5.0f;
        }
        result.badge = {5.0f, 5.0f, width, height, radius, 1, 0, 0};
        result.badge_y = text_y;
        result.advance = width + 5.0f;
    }
    if (metrics.title_width) {
        float width = (metrics.detail_width.value_or(0.0f) + *metrics.title_width) + 5.0f;
        if (rounded) {
            width += 5.0f;
            if (metrics.detail_width) {
                width += 3.0f;
            }
        }
        result.title = {result.advance + 5.0f, 5.0f, width, height, radius, 1, 0, 0};
        result.title_y = text_y;
        if (metrics.detail_width) {
            result.detail_x = (*metrics.title_width + 5.0f) + 3.0f;
            result.detail_y = ((height - 1.0f) - metrics.detail_line_height) * 0.5f;
        }
        result.advance += width + 5.0f;
    }
    return result;
}

HudTopRows layout_hud_top_rows(HudHeader header, std::string_view fps_label, bool rounded, uint32_t accent) {
    HudHeaderMetrics metrics{};
    metrics.title_line_height = hud_text_line_height(hud_header_title_size);
    if (header.badge) {
        metrics.badge_width = hud_icon_width(hud_header_badge_glyph, hud_header_badge_size);
    }
    if (header.title) {
        metrics.title_width = hud_text_width(header.title, hud_header_title_size);
        if (header.version) {
            metrics.detail_width = hud_text_width(header.version, hud_header_detail_size);
            metrics.detail_line_height = hud_text_line_height(hud_header_detail_size);
        }
    }

    HudTopRows rows{header, layout_hud_header(metrics, rounded), {}, accent};
    if (!fps_label.empty()) {
        rows.fps = HudFps::row(rows.layout.advance, hud_text_width(fps_label, fps_text_size),
                              metrics.title_line_height, rounded);
    }
    return rows;
}

}
