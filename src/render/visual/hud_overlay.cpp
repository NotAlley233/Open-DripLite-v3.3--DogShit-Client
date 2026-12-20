#include "hud_overlay.hpp"

#include <opendrip/hud_frame.h>
#include <opendrip/jvm.h>

#include "../../jvm/performance_counter.hpp"
#include "../../modules/shared/msvcrt_vsprintf.hpp"
#include "../../modules/visual/hud_font_metrics.hpp"
#include "../../modules/visual/name_tags_equipment.hpp"
#include "../../modules/utility/refill_inventory_hint.hpp"
#include "../../modules/visual/radar.hpp"
#include "../../modules/visual/tracers_arrows.hpp"
#include "../../modules/visual/player_esp_skeleton.hpp"
#include "bed_plates.hpp"
#include "fireballs_warning.hpp"
#include "hud_gl_internal.hpp"
#include "chat_panel.hpp"
#include "radar.hpp"
#include "../gl_alpha_test.hpp"
#include "../world_depth_gl.hpp"

#include <GL/gl.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>
#include <stdexcept>

#include "../rectangles.hpp"

namespace opendrip {

namespace {

constexpr float badge_x_inset = 3.5f;
constexpr float title_x_inset = 5.0f;

uint64_t hud_clock_ns() {
    if (const auto counter = read_performance_counter()) {
        return counter->nanoseconds();
    }
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count());
}

uint32_t accent_argb(const OpenDripJvmHudSettingsV1& settings) {
    const auto red = static_cast<uint32_t>(settings.accent_red * 255.0f);
    const auto green = static_cast<uint32_t>(settings.accent_green * 255.0f);
    const auto blue = static_cast<uint32_t>(settings.accent_blue * 255.0f);
    return 0xff000000U | (red << 16) | (green << 8) | blue;
}

std::array<int, 2> drawable_size(HWND window, HGLRC context) {
    RECT area{};
    if (window && GetClientRect(window, &area)) {
        return {area.right - area.left, area.bottom - area.top};
    }
    GLint viewport[4]{};
    if (context) {
        glGetIntegerv(GL_VIEWPORT, viewport);
    }
    return {viewport[2], viewport[3]};
}

float module_list_wave(uint64_t now_ms) {
    constexpr double period = 2.5;
    constexpr double two_pi = 6.283185307179586;
    const double cycle = std::fmod(static_cast<double>(now_ms) / 1000.0, period) / period;
    return static_cast<float>((cycle + static_cast<double>(0.0001f)) * two_pi);
}

struct HudDrawing {
    OpenDripHudGl& renderer;
    HudScissorState scissor;
    std::string_view label;
    const HudNoticeRows& notices;
    const HudModuleListRows& modules;
    const HudTopRows& top_rows;
    bool radar_has_top_row;
    std::optional<float> list_font_scale;
    HudLayoutSize& layout_size;
    HudLayoutSize& panel_layout_size;
    HudPanel& panel;
    std::optional<uint32_t> unread_count;
    HudUnreadBadge& unread_badge;
    const char* inventory_label;
    const HudRadar* radar;
    const FireballWarning* warning;
    const HudBedLabels* beds;
    bool& warning_active;
    HudFontState& font_state;
    const OpenDripJvmHudSettingsV1& settings;
    HudOverlay::HostQueries host;
    int pixel_width;
    int pixel_height;
    float half_width;
    float half_height;
    float width;
    float height;
    std::vector<OpenDripHudRow>& masks;
    std::vector<OpenDripHudColor>& colors;
    HudElementGlyphs& element_glyphs;
    std::vector<HudFontTextFragment>& text_scratch;
    std::vector<HudFontIcon>& icon_scratch;
    std::vector<FireballWarningArrow>& arrow_scratch;

    HudDrawing(OpenDripHudGl& renderer, std::string_view label, const HudNoticeRows& notices, const HudModuleListRows& modules,
               const HudTopRows& top_rows, bool radar_has_top_row, std::optional<float> list_font_scale,
               HudLayoutSize& layout_size, HudLayoutSize& panel_layout_size,
               HudPanel& panel, std::optional<uint32_t> unread_count, HudUnreadBadge& unread_badge,
               const char* inventory_label, const HudRadar* radar,
               const FireballWarning* warning, const HudBedLabels* beds, bool& warning_active,
               HudFontState& font_state,
               const OpenDripJvmHudSettingsV1& settings,
               int pixels_wide, int pixels_high, HudOverlay::HostQueries host,
               std::vector<OpenDripHudRow>& masks, std::vector<OpenDripHudColor>& colors,
               HudElementGlyphs& element_glyphs, std::vector<HudFontTextFragment>& text_scratch,
               std::vector<HudFontIcon>& icon_scratch, std::vector<FireballWarningArrow>& arrow_scratch)
        : renderer(renderer), scissor(renderer), label(label), notices(notices), modules(modules), top_rows(top_rows),
          radar_has_top_row(radar_has_top_row), list_font_scale(list_font_scale), layout_size(layout_size),
          panel_layout_size(panel_layout_size),
          panel(panel), unread_count(unread_count), unread_badge(unread_badge),
          inventory_label(inventory_label), radar(radar), warning(warning), beds(beds), warning_active(warning_active),
          font_state(font_state),
          settings(settings), host(host), pixel_width(pixels_wide), pixel_height(pixels_high),
          half_width(static_cast<float>(pixels_wide) * 0.5f),
          half_height(static_cast<float>(pixels_high) * 0.5f),
          width(static_cast<float>(pixels_wide) / (settings.scale + settings.scale)),
          height(static_cast<float>(pixels_high) / (settings.scale + settings.scale)),
          masks(masks), colors(colors), element_glyphs(element_glyphs), text_scratch(text_scratch),
          icon_scratch(icon_scratch), arrow_scratch(arrow_scratch) {}

    std::array<double, 16> projection() const {
        return hud_pixel_projection(half_width, half_height);
    }

    static int32_t query_scene_texture(void* context) {
        const auto& frame = *static_cast<const HudDrawing*>(context);
        return frame.host.scene_texture(frame.host.context);
    }

    OpenDripHudMaskV1 mask_for(float width, float height, float scale, const OpenDripHudRow* rows, size_t count) const {
        return {sizeof(OpenDripHudMaskV1), settings.rounded, width, height, rows, count,
                {scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
    }

    OpenDripHudMaskV1 mask() const {
        return mask_for(width, height, settings.scale, masks.data(), masks.size());
    }

    void append_mask(const OpenDripHudRow& row, OpenDripHudColor color = {}) {
        masks.push_back(row);
        colors.push_back(color);
    }

    OpenDripHudColor accent() const {
        return {settings.accent_red, settings.accent_green, settings.accent_blue, 1.0f};
    }

    bool row_linear_coverage() const {
        return settings.rounded != 0 || settings.scale >= 1.25f;
    }

    bool has_main_rows() const {
        return top_rows.header.badge || top_rows.header.title || !label.empty() ||
               !modules.rows().empty() || !notices.rows().empty();
    }

    void append_positioned_text(std::vector<HudFontTextFragment>& fragments, OpenDripHudText text,
                                float parameter, float wave = 0.0f) const {
        if (text.text) {
            const float thickness = (parameter - settings.scale) * (settings.rounded ? 0.05f : 0.04f);
            const HudFontStyle style{row_linear_coverage(), host.drop_shadow.value_or(settings.rounded == 0), thickness};
            fragments.push_back({text, style, wave});
        }
    }

    void append_row_text(std::vector<HudFontTextFragment>& fragments, const OpenDripHudRow& row,
                         OpenDripHudText text, float parameter, float wave = 0.0f) const {
        text.x = row.x + text.x;
        text.y = (row.y + text.y) + 0.5f;
        append_positioned_text(fragments, text, parameter, wave);
    }

    void append_header_text(std::vector<HudFontTextFragment>& fragments) const {
        const auto& header = top_rows.header;
        const auto& layout = top_rows.layout;
        if (header.title) {
            append_row_text(fragments, layout.title,
                            {header.title, title_x_inset, layout.title_y, hud_header_title_size,
                             top_rows.accent}, 3.5f);
            append_row_text(fragments, layout.title,
                            {header.version, layout.detail_x, layout.detail_y,
                             hud_header_detail_size, 0xffaaaaaaU}, 3.5f);
        }
        if (!label.empty()) {
            const auto& fps = top_rows.fps;
            append_row_text(fragments, fps.mask, {label.data(), fps.text_x, fps.text_y, fps_text_size, 0xffccccccU},
                            3.5f);
        }
    }

    std::optional<float> panel_dimension(bool horizontal) {
        return panel_layout_size.dimension(horizontal, panel.unread.panel_scale, [&](bool width) {
            if (host.display_dimension) {
                if (const auto size = host.display_dimension(host.context, width)) {
                    return *size;
                }
            }
            return width ? pixel_width : pixel_height;
        });
    }

    bool draw_unread() {
        if (!unread_badge.observe(unread_count, host.chat_open, host.wall_millis)) {
            return true;
        }
        const auto& unread = panel.unread;
        const auto panel_height = panel_dimension(false);
        const auto panel_width = panel_dimension(true);
        if (!panel_width || !panel_height) {
            return true;
        }
        const float text_size = HudUnreadBadge::text_size(unread.panel_scale);
        char message[32]{};
        legacy_format(message, "%d", static_cast<int32_t>(*unread_count));
        const auto layout = unread_badge.layout(host.wall_millis, *panel_height, unread.left_offset,
                                                hud_text_width(hud_panel_badge_marker, text_size),
                                                hud_text_width(message, text_size), hud_text_line_height(text_size));
        const auto mask = mask_for(*panel_width, *panel_height, unread.panel_scale, &layout.mask, 1);
        const auto transform = projection();
        // Straight badges still clear and composite the mask before drawing text.
        if (hud_gl_draw_background(&renderer, &mask, transform.data(), settings.mode, settings.effects,
                                   HudBlendEquation::inherit, HudScissor::inherit, true, nullptr, nullptr,
                                   HudRaster::window_frame) != OPENDRIP_OK) {
            return false;
        }

        const float y = (layout.mask.y + layout.text_y) + 0.5f;
        const float thickness = (3.0f - unread.panel_scale) * 0.075f;
        const std::array<HudPanelTextFragment, 2> text{{
            {{hud_panel_badge_marker, layout.mask.x + 5.0f, y, text_size, hud_panel_accent_argb(unread)}, thickness},
            {{message, layout.mask.x + layout.text_x, y, text_size, 0xffeeeeeeU}, thickness},
        }};
        font_state = {unread.panel_scale >= 1.25f, true};
        const bool drawn = hud_gl_draw_panel_text(renderer, text.data(), text.size(), transform.data(),
                                                  unread.panel_scale, font_state.linear_coverage, host.legacy_client);
        font_state.shadow = false;
        return drawn;
    }

    bool draw_panel() {
        if (host.prepare_panel) {
            host.prepare_panel(host.context);
        }
        font_state = {false, true};
        if (!panel.unread.panel_open) {
            return !panel.show_unread || draw_unread();
        }
        const auto panel_width = panel_dimension(true);
        const auto panel_height = panel_dimension(false);
        const bool drawn = !panel_width || !panel_height ||
            draw_open_hud_panel(renderer, panel, settings, *panel_width, *panel_height, host.wall_millis,
                                projection().data(), {pixel_width, pixel_height}, host.legacy_client, font_state, scissor);
        font_state.shadow = false;
        return drawn;
    }

    bool draw_inventory_hint(const double* transform) const {
        if (!inventory_label) {
            return true;
        }
        constexpr float size = hud_inventory_hint_text_size;
        const auto layout = layout_hud_inventory_hint(half_width, half_height, hud_text_width(inventory_label, size),
                                                       host.wall_millis);
        const OpenDripHudText caption{inventory_label, layout.x, layout.y, size, layout.argb};
        return hud_gl_draw_font_text(renderer, caption, transform, 1.0f,
                                     {font_state.linear_coverage, font_state.shadow, 0.1f});
    }

    bool draw_radar(const double* transform) const {
        return !radar || draw_hud_radar(renderer, *radar, settings, hud_text_line_height(hud_header_title_size),
                                        half_width, half_height, transform, radar_has_top_row, host.legacy_client);
    }

    void prepare_rows() {
        for (const auto& row : modules.rows()) {
            append_mask(row.mask);
        }
        if (settings.rounded) {
            if (top_rows.header.badge) {
                append_mask(top_rows.layout.badge);
            }
            if (top_rows.header.title) {
                append_mask(top_rows.layout.title);
            }
            if (!label.empty()) {
                append_mask(top_rows.fps.mask);
            }
        }
        for (const auto& notice : notices.rows()) {
            append_mask(notice.background);
            append_mask(notice.progress, notice.progress_color);
        }
    }

    template<class DrawIcon>
    bool draw_notices(std::vector<HudFontTextFragment>& text, bool batched, DrawIcon&& draw_icon) const {
        for (const auto& notice : notices.rows()) {
            append_row_text(text, notice.background, notice.title, 2.5f);
            if (notice.glyph == ' ') {
                append_row_text(text, notice.background, notice.message, 2.5f);
                continue;
            }
            auto message = notice.message;
            message.y = (notice.background.y + message.y) + 0.5f;
            const HudFontIcon icon{notice.glyph, notice.background.x + message.x, message.y, notice_glyph_size,
                                   hud_notice_argb(notice.progress_color),
                                   row_linear_coverage() || notice.glyph == hud_header_badge_glyph};
            if (!draw_icon(icon)) {
                return false;
            }
            const float glyph_advance = hud_icon_width(notice.glyph, notice_glyph_size) + notice_glyph_gap;
            message.x = hud_notice_message_x(notice.background.x, message.x, glyph_advance, batched);
            append_positioned_text(text, message, 2.5f);
        }
        return true;
    }

    bool draw_player_arrows() const {
        const auto* frame = host.player_arrows;
        if (!frame) {
            return true;
        }
        set_world_blend_enabled(true);
        set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        auto& arrows = arrow_scratch;
        for (const auto& record : frame->records) {
            if (frame->hide_excluded && record.excluded) {
                continue;
            }
            if (auto arrow = layout_player_arrow(player_arrow_record(record), frame->camera, frame->settings,
                                                frame->version, half_width, half_height, host.wall_millis)) {
                arrows.push_back(*arrow);
            }
        }
        return hud_gl_draw_arrows(renderer, arrows, projection().data());
    }

    bool capture_screen_overlay() {
        const auto* frame = host.screen_overlay;
        if (!frame) {
            return true;
        }
        const auto& overlay_settings = frame->settings;
        const bool draw_rectangles = overlay_settings.show_health_bar ||
                                     (overlay_settings.box && static_cast<unsigned>(overlay_settings.box->mode) < 2);
        if (!draw_rectangles && !overlay_settings.show_armor && !overlay_settings.show_held) {
            return true;
        }
        const bool legacy = frame->version <= 36;
        if (legacy) {
            set_world_texture_enabled(false);
        }
        set_world_line_smooth(false);
        set_world_lighting(false);
        // The following arrow and HUD draws see the cull state set by the screen overlay.
        set_world_cull_test(false);
        set_world_blend_enabled(true);
        set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        const bool batched = hud_gl_uses_batched_text(renderer);
        const auto physical_width = static_cast<float>(pixel_width);
        const auto physical_height = static_cast<float>(pixel_height);
        const PlayerTagEquipment empty_equipment{};
        RectangleBatch rectangles;
        bool equipment_submitted = false;
        for (std::size_t index = 0; index < frame->records.size(); ++index) {
            const auto& record = frame->records[index];
            if (frame->hide_excluded && record.excluded) {
                continue;
            }
            const auto& equipment = index < frame->equipment.size() ? frame->equipment[index] : empty_equipment;
            const auto layout = layout_player_screen_equipment(record, equipment, frame->camera,
                overlay_settings, frame->version, physical_width, physical_height);
            if (!layout) {
                continue;
            }
            if (layout->submitted_icon && !equipment_submitted) {
                hud_gl_prepare_equipment_atlas(renderer);
                equipment_submitted = true;
            }
            for (const auto& rect : layout->rectangles) {
                const OpenDripHudColor fill{rect.fill[0], rect.fill[1], rect.fill[2], rect.fill[3]};
                const OpenDripHudColor outline{rect.outline[0], rect.outline[1], rect.outline[2], rect.outline[3]};
                rectangles.add(rect.x, rect.y, rect.width, rect.height, physical_width, physical_height,
                               rect.radii, fill, outline, rect.outline_width * 0.25f);
            }
            if (layout->annotation_style_set) {
                font_state = {false, true};
            }
            for (const auto& icon : layout->icons) {
                if (!batched || element_glyphs.icons.size() == hud_equipment_capacity) {
                    break;
                }
                element_glyphs.icons.push_back({icon.x, icon.y, icon.size, icon.argb, icon.glyph, icon.glint});
            }
            for (const auto& annotation : layout->annotations) {
                const auto label = format_player_equipment_annotation(annotation.template_index, annotation.level);
                if (label.front()) {
                    element_glyphs.captions.push_back({label.data(), annotation.x, annotation.y, annotation.size,
                                                       annotation.argb, true});
                }
            }
        }
        const auto transform = projection();
        const bool straight_alpha = batched || element_glyphs.captions.empty();
        if (!batched) {
            if (!hud_gl_draw_element_captions(renderer, element_glyphs.captions, transform.data(), host.legacy_client)) {
                return false;
            }
            element_glyphs.captions.clear();
        }
        constexpr double identity[]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        const bool drawn = !draw_rectangles || hud_gl_draw_label(renderer, rectangles, transform.data(), identity,
                                                                0.2f, straight_alpha, HudRaster::window_frame);
        set_world_line_smooth(true);
        set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        return drawn;
    }

    static int capture(void* context, OpenDripHudLayer layer) {
        auto& frame = *static_cast<HudDrawing*>(context);
        try {
            if (layer == OPENDRIP_HUD_ELEMENTS) {
                const bool visible_beds = frame.beds && frame.beds->view && !frame.beds->world.labels().empty();
                if (!frame.capture_screen_overlay() || !frame.draw_player_arrows()) {
                    return 0;
                }
                if (frame.beds) {
                    // The module callback publishes its blend and font state before
                    // checking the label vector, even when the batch stays empty.
                    set_world_blend_enabled(true);
                    set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                    frame.font_state = {false, true};
                }
                return !visible_beds || draw_hud_bed_labels(frame.renderer, *frame.beds,
                                                         static_cast<float>(frame.pixel_width),
                                                         static_cast<float>(frame.pixel_height), frame.settings.mode != 0,
                                                         frame.host.legacy_client, frame.element_glyphs);
            }
            if (layer == OPENDRIP_HUD_COMBINED) {
                if (frame.warning && frame.host.prepare_warning) {
                    frame.host.prepare_warning(frame.host.context);
                }
                return !frame.warning || draw_fireball_warning(frame.renderer, *frame.warning,
                    frame.pixel_width, frame.pixel_height, frame.host.wall_millis, frame.warning_active, frame.font_state);
            }
            if (layer != OPENDRIP_HUD_ROWS) {
                return 1;
            }
            if (frame.panel.enabled(frame.host.enabled) && !frame.draw_panel()) {
                return 0;
            }
            if (!frame.host.enabled || !frame.has_main_rows()) {
                return 1;
            }
            frame.prepare_rows();
            const auto mask = frame.mask();
            const auto projection = frame.projection();
            return hud_gl_draw_background(&frame.renderer, &mask, projection.data(), frame.settings.mode,
                                          frame.settings.effects, HudBlendEquation::inherit,
                                          HudScissor::inherit, true, nullptr, nullptr,
                                          HudRaster::window_frame) == OPENDRIP_OK;
        } catch (const std::bad_alloc&) {
            return 0;
        } catch (const std::length_error&) {
            return 0;
        }
    }

    static int draw_text(void* context, OpenDripHudLayer layer) {
        const auto& frame = *static_cast<HudDrawing*>(context);
        try {
            if (layer == OPENDRIP_HUD_ELEMENTS || layer == OPENDRIP_HUD_FOREGROUND) {
                const auto projection = frame.projection();
                return hud_gl_draw_equipment_icons(frame.renderer, frame.element_glyphs.icons, projection.data()) &&
                       hud_gl_draw_element_captions(frame.renderer, frame.element_glyphs.captions, projection.data(),
                                                    frame.host.legacy_client);
            }
            if (layer != OPENDRIP_HUD_ROWS) {
                return 1;
            }
            const auto projection = frame.projection();
            if (!frame.host.enabled || !frame.has_main_rows()) {
                return frame.draw_inventory_hint(projection.data()) && frame.draw_radar(projection.data());
            }
            auto& text = frame.text_scratch;
            auto& icons = frame.icon_scratch;
            text.clear();
            icons.clear();
            const bool batched = hud_gl_uses_batched_text(frame.renderer);
            const bool rounded = frame.settings.rounded != 0;
            const auto accent = frame.accent();
            const float wave_base = accent.red >= 0.8f && accent.green >= 0.8f && accent.blue >= 0.8f ? 0.1f : 1.0f;
            const std::array wave_color{wave_base, wave_base, wave_base};
            const auto mask = frame.mask();
            const auto submit_text = [&] {
                return hud_gl_draw_font_fragments(frame.renderer, text, projection.data(), frame.settings.scale,
                                                  frame.host.legacy_client, wave_color);
            };
            const auto submit_icons = [&](const HudFontIcon* items, std::size_t count) {
                return hud_gl_draw_font_icons(frame.renderer, items, count, projection.data(), frame.settings.scale,
                                              frame.host.drop_shadow.value_or(!rounded));
            };
            const auto draw_icon = [&](const HudFontIcon& icon) {
                if (batched) {
                    icons.push_back(icon);
                    return true;
                }
                if (!submit_text()) {
                    return false;
                }
                text.clear();
                return submit_icons(&icon, 1);
            };
            const float wave = module_list_wave(frame.host.wall_millis);
            for (const auto& row : frame.modules.rows()) {
                for (size_t index = 0; index < row.text_count; ++index) {
                    frame.append_row_text(text, row.mask, row.text[index], 3.0f, wave);
                }
            }
            if (frame.top_rows.header.badge) {
                const auto& layout = frame.top_rows.layout;
                if (!draw_icon({hud_header_badge_glyph, layout.badge.x + badge_x_inset,
                                layout.badge.y + layout.badge_y + 0.5f, hud_header_badge_size,
                                frame.top_rows.accent, true})) {
                    return 0;
                }
            }
            frame.append_header_text(text);
            if (!frame.draw_notices(text, batched, draw_icon)) {
                return 0;
            }
            const auto submit_colors = [&] {
                return hud_gl_draw_post_colors(&frame.renderer, &mask, frame.colors.data(), projection.data(),
                                               HudBlendEquation::inherit, HudScissor::inherit) == OPENDRIP_OK;
            };
            if (!(batched ? submit_icons(icons.data(), icons.size()) : submit_text()) || !submit_colors()) {
                return 0;
            }
            // A nonempty main HUD callback leaves only its coverage mode for the hint.
            frame.font_state = {frame.row_linear_coverage(), false};
            const float list_height = frame.modules.height();
            const auto list_width = frame.layout_size.refresh_rounded_list_width(
                rounded && frame.list_font_scale, list_height, frame.settings.scale, [&](bool width) {
                if (frame.host.display_dimension) {
                    if (const auto size = frame.host.display_dimension(frame.host.context, width)) {
                        return *size;
                    }
                }
                return frame.pixel_width;
            });
            if (list_width) {
                const double scale = frame.settings.scale;
                const float center = ((*list_width - 2.0f) + 2.0f) - 1.0f;
                const std::array<double, 16> model{scale, 0, 0, 0, 0, scale * list_height, 0, 0,
                                                   0, 0, 0, 0, scale * center, 0, 0, 1};
                constexpr float base_font_size = 128.0f;
                const float line_height = hud_text_line_height(base_font_size) * *frame.list_font_scale;
                if (!hud_gl_draw_rounded_list_edge(frame.renderer, projection.data(), model.data(), accent,
                                                   wave_base, line_height, wave)) {
                    return 0;
                }
            }
            return frame.draw_inventory_hint(projection.data()) && frame.draw_radar(projection.data()) &&
                   (!batched || submit_text());
        } catch (const std::bad_alloc&) {
            return 0;
        } catch (const std::length_error&) {
            return 0;
        }
    }
};

}

HudOverlay::HudOverlay() {
    fps_.reset(hud_clock_ns());
}

bool HudOverlay::renderer_ready() {
    const auto gl_context = wglGetCurrentContext();
    if (!gl_context) {
        return false;
    }
    if (!renderer_ && attempted_context_ != gl_context) {
        attempted_context_ = gl_context;
        renderer_ = opendrip_hud_gl_create();
    }
    return renderer_ && hud_gl_is_current(*renderer_);
}

void HudOverlay::observe_gui_tick(std::optional<int32_t> tick) noexcept {
    if (layout_size_.observe_tick(tick)) {
        panel_layout_size_.invalidate();
        physical_pixels_ = {-1, -1};
    }
}

struct HudOverlay::DisplayDimensions {
    void* context;
    DisplayDimension query;
    HGLRC gl_context = wglGetCurrentContext();
    HDC dc = wglGetCurrentDC();
    HWND window = dc ? WindowFromDC(dc) : nullptr;
    std::optional<std::array<int, 2>> fallback{};

    int operator()(bool width) {
        if (query) {
            if (const auto size = query(context, width)) {
                return *size;
            }
        }
        if (!fallback) {
            fallback = drawable_size(window, gl_context);
        }
        return (*fallback)[width ? 0 : 1];
    }
};

void HudOverlay::observe_draw_surface(const DisplayDimensions& dimensions) noexcept {
    const std::array<void*, 2> surface{dimensions.gl_context, dimensions.window ?
        static_cast<void*>(dimensions.window) : static_cast<void*>(dimensions.dc)};
    if (draw_surface_ != surface) {
        draw_surface_ = surface;
        layout_size_.invalidate();
        panel_layout_size_.invalidate();
        physical_pixels_ = {-1, -1};
    }
}

std::array<int, 2> HudOverlay::physical_size(DisplayDimensions& dimensions) {
    auto& [width, height] = physical_pixels_;
    if (width == -1) {
        width = dimensions(true);
    }
    if (height == -1) {
        height = dimensions(false);
    }
    return physical_pixels_;
}

std::array<int, 2> HudOverlay::physical_size(void* context, DisplayDimension query) {
    DisplayDimensions dimensions{context, query};
    observe_draw_surface(dimensions);
    return physical_size(dimensions);
}

void HudOverlay::rebuild_rows(HudNoticeQueue& notices, const std::shared_ptr<HudModuleList>& modules,
                              const HudHeader& header, const OpenDripJvmHudSettingsV1& settings,
                              HudNoticeClock notice_clock, RowInputs host) {
    DisplayDimensions dimensions{host.context, host.display_dimension};
    observe_draw_surface(dimensions);
    const auto read_dimension = [&](bool width) { return dimensions(width); };
    // COMBINED publishes the warning state after the ROWS capture.
    const auto logical_width = layout_size_.dimension(true, settings.scale, read_dimension);
    const auto accent = accent_argb(settings);
    module_rows_.rebuild(modules, logical_width, host.wall_millis,
                         settings.rounded != 0, accent, warning_active_, host.timer_active,
                         host.lag_range_active, host.module_list_live, host.module_scale);
    fps_.rebuild_row(host.wall_millis, settings.show_fps != 0, settings.lowercase_notices != 0);
    top_rows_ = layout_hud_top_rows(header, fps_.row_label(), settings.rounded != 0, accent);
    if (settings.show_notices) {
        const auto logical_height = layout_size_.dimension(false, settings.scale, read_dimension);
        if (logical_width && logical_height) {
            notice_rows_.rebuild(notices, *logical_width, *logical_height, notice_clock,
                                 {settings.accent_red, settings.accent_green, settings.accent_blue, 1.0f});
        }
    } else {
        notice_rows_.clear();
    }
}

void HudOverlay::frame(const HudHeader& header, HudPanel& panel, const HudInventoryHint* inventory_hint,
                       const HudRadar* radar, const FireballWarning* warning, const HudBedLabels* beds,
                       std::optional<float> list_font_scale, const OpenDripJvmHudSettingsV1& settings,
                       HostQueries host, GlBlurWork& work) {
    // 0x2eb77 checks the live view before 0x8470 can touch the marker.
    if (!host.enter_stage16) {
        return;
    }
    // 0x84b0/0x84f7 precede the retained eye, size and rendering checks.
    static std::atomic<bool> stage16_started{false};
    if (!stage16_started.exchange(true, std::memory_order_acq_rel) || !host.draw_hud) {
        return;
    }
    DisplayDimensions dimensions{host.context, host.display_dimension};
    observe_draw_surface(dimensions);
    const char* inventory_label = nullptr;
    if (inventory_hint && inventory_hint->counts) {
        switch (choose_hud_inventory_hint(true, *inventory_hint->counts)) {
            case HudInventoryHintCategory::first:
                inventory_label = inventory_hint->first_label.c_str();
                break;
            case HudInventoryHintCategory::second:
                inventory_label = inventory_hint->second_label.c_str();
                break;
            case HudInventoryHintCategory::none:
                break;
        }
    }
    const auto record_unread_count = panel.unread_count();
    const auto* visible_radar = radar && radar->settings.enabled && radar->view ? radar : nullptr;
    const auto caption = host.enabled ? fps_.row_label() : std::string_view{};
    const bool radar_has_top_row = host.enabled && (settings.show_fps || header.badge || header.title);
    if (dimensions.gl_context) {
        const auto [width, height] = physical_size(dimensions);
        std::optional<WorldRasterScope> raster;
        if (host.raster_cache || host.texture_cache) {
            const bool fixed_pipeline = host.legacy_client &&
                (renderer_ && hud_gl_is_current(*renderer_) ? hud_gl_fixed_alpha_available(*renderer_)
                                                            : fixed_alpha_test_available());
            if (host.raster_cache) {
                const auto state = host.raster_cache->read(host.raster_cache->context, fixed_pipeline);
                raster.emplace(state.depth, state.cull, state.blend, state.lighting, state.alpha);
            } else {
                raster.emplace(std::nullopt, std::nullopt);
            }
            if (host.legacy_client) {
                raster->track_legacy_line_smooth();
            }
            if (host.texture_cache) {
                hud_gl_begin_textures(renderer_, *raster, host.texture_cache->read(host.texture_cache->context),
                                      fixed_pipeline);
            }
            set_world_alpha_test(false);
        }
        if (width < 5 || height < 5) {
            if (raster) {
                raster->leave_texture_unit_selected();
            }
            return;
        }
        if (renderer_ready()) {
            masks_.clear();
            colors_.clear();
            element_glyphs_.icons.clear();
            element_glyphs_.captions.clear();
            text_scratch_.clear();
            icon_scratch_.clear();
            arrow_scratch_.clear();
            HudDrawing drawing(*renderer_, caption, notice_rows_, module_rows_, top_rows_, radar_has_top_row,
                               list_font_scale, layout_size_, panel_layout_size_,
                               panel, record_unread_count, unread_badge_,
                               inventory_label, visible_radar, warning, beds, warning_active_, font_state_,
                               settings, width, height, host, masks_, colors_, element_glyphs_,
                               text_scratch_, icon_scratch_, arrow_scratch_);
            if (std::isfinite(drawing.width) && std::isfinite(drawing.height)) {
                const auto cache_millis = hud_clock_ns() / 1'000'000;
                const OpenDripHudGlFrameV1 frame{sizeof(frame), cache_millis, settings.mode, settings.effects,
                                               &drawing, HudDrawing::capture, HudDrawing::draw_text, nullptr};
                hud_gl_draw_window_frame(*renderer_, frame, work, width, height, HudDrawing::query_scene_texture,
                                         host.legacy_client, host.clear_color_cache, host.texture_cache, host.raster_cache);
            }
        }
    }
}

void HudOverlay::sample_fps() {
    fps_.sample(hud_clock_ns());
}

bool HudOverlay::stop() {
    if (renderer_) {
        if (opendrip_hud_gl_destroy(renderer_) != OPENDRIP_OK) {
            return false;
        }
        renderer_ = nullptr;
    }
    unread_badge_ = {};
    attempted_context_ = nullptr;
    fps_.reset(hud_clock_ns());
    layout_size_ = {};
    panel_layout_size_.invalidate();
    module_rows_ = {};
    top_rows_ = {};
    notice_rows_.clear();
    draw_surface_ = {};
    physical_pixels_ = {-1, -1};
    warning_active_ = false;
    font_state_ = {};
    masks_ = {};
    colors_ = {};
    element_glyphs_ = {};
    text_scratch_ = {};
    icon_scratch_ = {};
    arrow_scratch_ = {};
    return true;
}

}
