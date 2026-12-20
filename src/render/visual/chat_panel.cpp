#include "chat_panel.hpp"

#include "../../modules/shared/msvcrt_vsprintf.hpp"
#include "../../modules/visual/chat_panel_count.hpp"
#include "../../modules/visual/chat_panel_wrap.hpp"
#include "../../modules/visual/hud_ease.hpp"
#include "../../modules/visual/hud_font_metrics.hpp"
#include "hud_gl_internal.hpp"
#include "../rectangles.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace opendrip {

namespace {

struct RecordLines {
    float advance;
    uint8_t marker;
    std::vector<HudPanelBodyLine> body;
};

float marker_advance(uint8_t glyph, float size) {
    return glyph == ' ' ? 0.0f : hud_icon_width(glyph, size) + 1.5f;
}

uint32_t text_color(const OpenDripJvmHudUnreadV1& settings, const HudPanelRecord& record) {
    if (!record.use_accent) {
        return record.read ? 0xffc0c0c0U : 0xffd6d6d6U;
    }
    return hud_panel_accent_argb(settings);
}

OpenDripHudColor border_color(uint8_t state, float neutral) {
    switch (state) {
        case 1: return {0.0f, 0.6f, 0.0f, 0.5f};
        case 2: return {0.6f, 0.0f, 0.0f, 0.5f};
        default: return {neutral, neutral, neutral, 0.5f};
    }
}

bool draw_panel_composer(OpenDripHudGl& renderer, const HudPanel& panel,
                         const OpenDripHudMaskV1& mask, float frame_x, float size, float margin, uint64_t wall_millis,
                         const double* projection, const std::array<int, 2>& frame_size,
                         HudFontState& font_state, HudScissorState& scissor) {
    const float height = mask.viewport_height;
    const float line_height = hud_text_line_height(size);
    const float box_width = 300.0f - (margin + margin);
    const float box_height = margin + line_height;
    const float box_y = (height + (-margin - margin)) - box_height;
    const float box_x = frame_x + margin;
    const auto state = panel.border_state.value_or(0);
    const float scale = panel.unread.panel_scale;
    const bool linear = panel.text_scale >= 1.25f;
    constexpr float edge_width = 0.2f;
    // Preserve the single-precision thickness constants used by the two font programs.
    constexpr float status_thickness = 0x1.70a3d6p-4f;
    constexpr float draft_thickness = 0x1.999998p-5f;
    const float text_inset = margin * 0.5f;
    const float text_y = (box_y + box_height * 0.5f) - line_height * 0.5f;
    float status_advance = 0.0f;
    RectangleBatch chrome;
    const OpenDripHudRow box{box_x, box_y, box_width, box_height, 2.0f, 1, 0, 0};
    // Immediate rectangles can cover pixels beyond their nominal bounds.
    chrome.add_unclipped(box, {0.2f, 0.2f, 0.2f, 0.4f}, border_color(state, 0.3f), 2.0f * 0.25f);
    if (!hud_gl_draw_label(renderer, chrome, projection, mask.model_view, edge_width, false, HudRaster::window_frame)) {
        return false;
    }
    font_state.linear_coverage = linear;
    if (state == 1 || state == 2) {
        // Module 4 +0x100 and +0xf0 provide the two composer state labels.
        const OpenDripHudText indicator{state == 1 ? "BETA" : "STAFF", box_x + text_inset, text_y, size,
                                        state == 1 ? 0xff33ff33U : 0x0ffd3333U};
        font_state.shadow = false;
        if (!hud_gl_draw_font_text(renderer, indicator, projection, scale, {linear, false, status_thickness})) {
            return false;
        }
        status_advance = hud_text_width(indicator.text, size) + text_inset;
    }
    const float text_x = (box_x + status_advance) + text_inset;
    const float clip_width = (box_width - status_advance) - margin;
    const auto& composer = panel.composer();
    const auto draft = composer.draft();
    const size_t cursor = composer.cursor();
    const size_t anchor = composer.anchor();
    const float cursor_width = hud_text_width(draft.substr(0, cursor), size);
    const float draft_width = hud_text_width(draft, size);
    const float shift = draft_width > clip_width
        ? std::max(clip_width - draft_width, std::min(0.0f, clip_width - cursor_width)) : 0.0f;

    const OpenDripHudText label{draft.empty() ? "Type a message..." : draft.data(), text_x + shift, text_y, size,
                                draft.empty() ? 0xffa0a0a0U : 0xffd6d6d6U};
    scissor.begin(hud_project_frame_clip({text_x, box_y, clip_width, box_height}, scale, projection, frame_size));
    font_state.shadow = true;
    if (!hud_gl_draw_font_text(renderer, label, projection, scale, {linear, true, draft_thickness})) {
        return false;
    }
    if (cursor != anchor) {
        const size_t first = std::min(cursor, anchor);
        const float selection_start = hud_text_width(draft.substr(0, first), size);
        const float selection_width = hud_text_width(composer.selected_text(), size);
        const OpenDripHudRow selection{hud_panel_composer_x(text_x, selection_start, shift), text_y, selection_width,
                                        line_height, 0.5f, 1, 0, 0};
        RectangleBatch selected;
        selected.add_unclipped(selection, {0.4f, 0.4f, 0.4f, 0.5f});
        if (!hud_gl_draw_label(renderer, selected, projection, mask.model_view, edge_width, false,
                               HudRaster::window_frame)) {
            return false;
        }
    }
    scissor.end();

    const float wave = hud_sine_wave(wall_millis, 750.0);
    const float alpha = 0.2f + 0.8f * wave;
    const float caret_height = line_height + 2.0f;
    const OpenDripHudRow caret{hud_panel_composer_x(text_x, cursor_width, shift),
                               (box_y + box_height * 0.5f) - caret_height * 0.5f,
                               1.0f, caret_height, 0.5f, 1, 0, 0};
    RectangleBatch caret_batch;
    caret_batch.add_unclipped(caret, {0.7f, 0.7f, 0.7f, alpha});
    return hud_gl_draw_label(renderer, caret_batch, projection, mask.model_view, edge_width, false,
                             HudRaster::window_frame);
}

}

bool draw_open_hud_panel(OpenDripHudGl& renderer, HudPanel& panel, const OpenDripJvmHudSettingsV1& settings,
                         float width, float height, uint64_t wall_millis, const double* projection,
                         const std::array<int, 2>& frame_size, bool legacy,
                         HudFontState& font_state, HudScissorState& scissor) {
    const bool has_list = panel.has_list();
    const float scale = panel.unread.panel_scale;
    const float margin = 5.0f / scale;
    if (!std::isfinite(margin)) {
        return true;
    }
    constexpr float count_size = hud_panel_count_text_size;
    char status_label[32]{};
    const auto count = has_list ? std::optional(panel.status.available ? panel.status.count : -1) : std::nullopt;
    HudPanelCountMetrics count_metrics{scale, panel.text_scale, width, height, 0, 0, 0, panel.status.anchor};
    if (count && *count > 0) {
        legacy_format(status_label, "%d online", *count);
        count_metrics.text_width = hud_text_width(status_label, count_size);
        count_metrics.marker_width = hud_text_width(hud_panel_badge_marker, count_size);
        count_metrics.line_height = hud_text_line_height(count_size);
    }
    const auto status = layout_hud_panel_count(true, count, count_metrics);
    if (status.clear_left_offset) {
        panel.unread.left_offset = 0.0f;
    }

    const auto frame_row = hud_panel_frame(width, height, margin, panel.status.anchor == 1);
    const size_t mask_rows = status.visible ? 1 : 0;
    const OpenDripHudMaskV1 mask{sizeof(mask), settings.rounded, width, height, &status.mask, mask_rows,
                               {scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
    RectangleBatch frame_mask;
    frame_mask.add(frame_row, width, height);
    if (hud_gl_draw_background(&renderer, &mask, projection, settings.mode, settings.effects,
                               HudBlendEquation::inherit, HudScissor::inherit, true, &frame_mask, nullptr,
                               HudRaster::window_frame) != OPENDRIP_OK) {
        return false;
    }
    if (has_list) {
        RectangleBatch border;
        // The border's RGB and alpha are separate inputs to the sampled shader.
        border.add(frame_row, width, height, {}, border_color(panel.border_state.value_or(0), 0.2f), 2.5f * 0.25f);
        if (!hud_gl_draw_label(renderer, border, projection, mask.model_view, 0.2f, false, HudRaster::window_frame)) {
            return false;
        }
    }

    const float inset = 2.0f / scale;
    const float row_width = 300.0f + (-margin - margin);
    const float row_x = panel.status.anchor == 1 ? ((width - row_width) - margin) - margin : margin + margin;
    const float body_size = panel.body_text_size();
    const float separator_size = (7.0f * panel.text_scale) / scale;
    if (!(separator_size > 0.0f) || body_size >= static_cast<float>(std::numeric_limits<int>::max())) {
        return true;
    }
    const float body_height = hud_text_line_height(body_size);
    scissor.begin(hud_project_frame_clip(hud_panel_history_clip(frame_row, margin, body_height), scale, projection,
                                         frame_size));
    if (!has_list) {
        scissor.end();
        return true;
    }
    const auto& records = panel.display_records().entries();
    const float pitch = body_height + inset;
    const float frame_height = (-margin - margin) + 200.0f;
    const float clip_height = frame_height - (body_height + margin);
    const float clip_bottom = ((height - margin) - (body_height + margin)) - margin;

    constexpr std::array<uint8_t, 6> markers{' ', 0x22, 0x21, 0x21, 0x27, 0x2c};
    constexpr char separator_label[] = "UNREAD";
    const float marker_size = body_size + 1.0f;
    const float message_thickness = (2.0f - scale) * 0.075f;
    const float separator_thickness = (3.0f - scale) * 0.075f;
    const bool linear = panel.text_scale >= 1.25f;
    font_state.linear_coverage = linear;
    const float separator_height = hud_text_line_height(separator_size);
    const float separator_pitch = separator_height + 2.0f;
    const bool has_unread = panel.display_records().unread_count().value_or(0) != 0;
    std::vector<RecordLines> lines;
    lines.reserve(records.size());
    float content_height = 0.0f;
    for (const auto& record : records) {
        const uint8_t marker = record.kind < markers.size() ? markers[record.kind] : markers.front();
        const float advance = (hud_panel_text_width(record.title, body_size) + 3.0f) + marker_advance(marker, body_size);
        const float first_width = (row_width - advance) + (-inset - inset);
        auto body = wrap_hud_panel_body(record.body, first_width, advance + first_width, body_size, hud_panel_text_width);
        content_height += static_cast<float>(body.size()) * pitch;
        lines.push_back({advance, marker, std::move(body)});
    }
    if (has_unread) {
        content_height += separator_pitch;
    }
    // Wheel input uses the layout bounds even when the history has no drawable rows.
    panel.scroll_limit = 2.0f * std::max(0.0f, content_height - clip_height);
    panel.scroll_offset = std::clamp(panel.scroll_offset, 0.0f, panel.scroll_limit);
    std::vector<HudPanelTextFragment> text;
    float y = (clip_bottom - content_height) + panel.scroll_offset * 0.5f;
    bool separated = false;
    for (size_t index = 0; index < records.size(); ++index) {
        const auto& record = records[index];
        const auto& row = lines[index];
        if (!record.read && !separated) {
            const float caption_width = hud_panel_text_width(separator_label, separator_size) + 3.0f;
            const float caption_x = row_x + (row_width - caption_width) * 0.5f;
            const auto separator = hud_panel_unread_separator(y, separator_height);
            text.push_back({{separator_label, caption_x, separator.caption_y, separator_size, 0xffa0a0a0U},
                            separator_thickness});
            separated = true;
            y = separator.message_y;
        }
        const float title_x = row_x + marker_advance(row.marker, marker_size);
        HudPanelTextFragment title{{record.title.c_str(), title_x, y + 0.5f, body_size, record.title_argb},
                                   message_thickness};
        if (row.marker != ' ') {
            title.icon = HudFontIcon{row.marker, row_x, y + 1.0f, marker_size, record.title_argb,
                                     linear, message_thickness};
        }
        text.push_back(title);
        const uint32_t body_argb = text_color(panel.unread, record);
        for (size_t line = 0; line < row.body.size(); ++line) {
            const float line_y = y + static_cast<float>(line) * pitch;
            const float body_x = row_x + (line == 0 ? row.advance : 0.0f);
            text.push_back({{row.body[line].text.c_str(), body_x, line_y + 0.5f, body_size, body_argb}, message_thickness});
        }
        y += static_cast<float>(row.body.size()) * pitch;
    }

    if (status.visible) {
        const float status_y = (status.mask.y + status.text_y) + 0.5f;
        text.push_back({{status_label, status.mask.x + status.text_x, status_y, count_size, hud_panel_count_label_argb},
                        message_thickness});
        text.push_back({{hud_panel_badge_marker, status.mask.x + status.marker_x, status_y, count_size,
                         hud_panel_count_marker_argb}, message_thickness});
    }
    if (!hud_gl_draw_panel_text(renderer, text.data(), text.size(), projection, scale, linear, legacy)) {
        return false;
    }
    scissor.end();
    return draw_panel_composer(renderer, panel, mask, frame_row.x, body_size, margin, wall_millis, projection, frame_size,
                               font_state, scissor);
}

}
