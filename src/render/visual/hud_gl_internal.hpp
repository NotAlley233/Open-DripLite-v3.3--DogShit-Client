#pragma once

#include <opendrip/hud_frame.h>
#include <opendrip/hud_list.h>

#include "../world_depth_gl.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace opendrip {

class RectangleBatch;
class GlBlurWork;
struct GlClearColorCache;
struct GlTextureCache;
struct FireballWarningArrow;

struct HudRasterInputs {
    bool blend;
    std::optional<WorldDepthState> depth;
    std::optional<WorldAlphaState> alpha;
    std::optional<bool> lighting;
    std::optional<bool> cull;
};

struct HudRasterCache {
    void* context;
    HudRasterInputs (*read)(void* context, bool fixed_pipeline);
    void (*write)(void* context, const WorldRasterScope& state);
};

struct HudViewportClip {
    int x, y, width, height;
};

class HudScissorState {
public:
    explicit HudScissorState(const OpenDripHudGl& renderer) : renderer_(renderer) {}
    ~HudScissorState();
    HudScissorState(const HudScissorState&) = delete;
    HudScissorState& operator=(const HudScissorState&) = delete;

    void begin(const HudViewportClip& clip);
    void end();

private:
    const OpenDripHudGl& renderer_;
    std::array<int, 4> previous_box_{};
    bool saved_ = false;
    bool previous_enabled_ = false;
    bool window_clip_open_ = false;
};

inline std::array<double, 16> hud_pixel_projection(float width, float height) {
    return {2.0f / width, 0, 0, 0,
            0, 2.0f / -height, 0, 0,
            0, 0, -0.0006664445390924811, 0,
            -1, 1, -0.9993335604667664, 1};
}

inline HudViewportClip hud_project_frame_clip(const std::array<float, 4>& rectangle, float scale,
                                               const double* projection, const std::array<int, 2>& frame_size) {
    // The drawing context supplies the physical frame size for scissoring.
    const auto project = [scale](float origin, float extent, double diagonal, double translation,
                                 int frame_extent) -> std::array<int, 2> {
        const auto pixel = [&](float coordinate) {
            const double model = static_cast<double>(coordinate) * scale;
            const double ndc = diagonal * model + translation;
            return static_cast<float>((ndc * 0.5 + 0.5) * frame_extent);
        };
        // Both projected corners and their signed difference are rounded to float before truncation.
        const float first = pixel(origin);
        const float last = pixel(origin + extent);
        const double span = std::trunc(static_cast<double>(last - first));
        const double start = std::trunc(static_cast<double>(first)) + std::min(0.0, span);
        const double length = std::abs(span);
        if (!(start >= std::numeric_limits<int>::min() && start <= std::numeric_limits<int>::max() &&
              length <= std::numeric_limits<int>::max())) {
            return {0, 0};
        }
        return {static_cast<int>(start), static_cast<int>(length)};
    };
    const auto [x, y, width, height] = rectangle;
    const auto [left, pixel_width] = project(x, width, projection[0], projection[12], frame_size[0]);
    const auto [bottom, pixel_height] = project(y, height, projection[5], projection[13], frame_size[1]);
    return {left, bottom, pixel_width, pixel_height};
}

inline constexpr std::size_t hud_equipment_capacity = 10'000;

struct HudEquipmentIcon {
    float x, y, size;
    uint32_t argb;
    uint8_t glyph;
    bool glint = false;
};

struct HudElementCaption {
    std::string text;
    float x, y, size;
    uint32_t argb;
    bool shadow;
};

struct HudElementGlyphs {
    std::vector<HudEquipmentIcon> icons;
    std::vector<HudElementCaption> captions;
};

struct HudFontIcon {
    uint8_t glyph;
    float x, y, size;
    uint32_t argb;
    bool linear_coverage;
    float thickness = 0.0f;
};

struct HudFontStyle {
    bool linear_coverage;
    bool shadow;
    float thickness;
};

// The screen and world callbacks inherit these fields from the same type 0 font.
struct HudFontState {
    bool linear_coverage = false;
    bool shadow = false;
};

struct HudPanelTextFragment {
    OpenDripHudText text;
    float thickness;
    std::optional<HudFontIcon> icon = std::nullopt;
};

struct HudFontTextFragment {
    OpenDripHudText text;
    HudFontStyle style;
    float wave = 0.0f;
};

enum class HudBlendEquation { additive, inherit };
enum class HudScissor { suspend, inherit };
enum class HudRaster { isolate, window_frame };

bool hud_gl_is_current(const OpenDripHudGl& renderer);
void hud_gl_begin_textures(const OpenDripHudGl* renderer, WorldRasterScope& raster,
                           WorldTextureState textures, bool fixed_pipeline) noexcept;
bool hud_gl_uses_batched_text(const OpenDripHudGl& renderer);
bool hud_gl_fixed_alpha_available(const OpenDripHudGl& renderer);

struct HudImmediateTextCacheStats {
    std::size_t hits = 0;
    std::size_t misses = 0;
    std::size_t uploads = 0;
    std::size_t color_uploads = 0;
    std::size_t entries = 0;
};
HudImmediateTextCacheStats hud_gl_immediate_text_cache_stats(const OpenDripHudGl& renderer);
void hud_gl_reset_immediate_text_cache_stats(OpenDripHudGl& renderer);
void hud_gl_advance_immediate_text_cache(OpenDripHudGl& renderer);
struct HudImmediateRectangle {
    float x, y, width, height;
    // Same corner order as the instanced rectangle shader's radii attribute.
    std::array<float, 4> corner_radii{};
    // fill is the interior color; outline is the outer color when outline_width > 0.
    OpenDripHudColor fill{};
    OpenDripHudColor outline{};
    float outline_width = 0.0f;
    // Optional captured wave pass: false selects gl_FragCoord.y, true gl_FragCoord.x.
    bool wave_direction = false;
    OpenDripHudColor wave_color{1.0f, 1.0f, 1.0f, 1.0f};
    float wave_offset = 0.0f;
    float wave_height = 0.0f;
};

int hud_gl_draw_background(OpenDripHudGl* renderer, const OpenDripHudMaskV1* mask,
                           const double* projection, int32_t mode, uint8_t effects, HudBlendEquation equation,
                           HudScissor scissor = HudScissor::suspend, bool reset_alpha = false,
                           const RectangleBatch* mask_overlay = nullptr,
                           const HudImmediateRectangle* immediate_mask = nullptr,
                           HudRaster raster = HudRaster::isolate);
int hud_gl_draw_post_colors(OpenDripHudGl* renderer, const OpenDripHudMaskV1* mask,
                            const OpenDripHudColor* colors, const double* projection, HudBlendEquation equation,
                            HudScissor scissor = HudScissor::suspend);
bool hud_gl_draw_rounded_list_edge(OpenDripHudGl& renderer, const double* projection, const double* model,
                                  const OpenDripHudColor& accent, float fade, float line_height, float phase,
                                  bool horizontal = false);
bool hud_gl_draw_label(OpenDripHudGl& renderer, const RectangleBatch& text,
                       const double* projection, const double* model, float edge_width, bool straight_alpha = false,
                       HudRaster raster = HudRaster::isolate);
bool hud_gl_draw_immediate_rectangles(OpenDripHudGl& renderer, const HudImmediateRectangle* rectangles, size_t count,
                                      const double* projection, const double* model);
bool hud_gl_prepare_equipment_atlas(OpenDripHudGl& renderer);
bool hud_gl_draw_equipment_icons(OpenDripHudGl& renderer, const std::vector<HudEquipmentIcon>& icons,
                                 const double* projection);
bool hud_gl_draw_element_captions(OpenDripHudGl& renderer, const std::vector<HudElementCaption>& captions,
                                  const double* projection, bool legacy);
bool hud_gl_draw_font_icons(OpenDripHudGl& renderer, const HudFontIcon* icons, std::size_t count,
                            const double* projection, float scale, bool shadow);
bool hud_gl_draw_font_text(OpenDripHudGl& renderer, const OpenDripHudText& text, const double* projection,
                           float scale, HudFontStyle style);
bool hud_gl_draw_panel_text(OpenDripHudGl& renderer, const HudPanelTextFragment* fragments, std::size_t count,
                            const double* projection, float scale, bool linear, bool legacy);
bool hud_gl_draw_font_fragments(OpenDripHudGl& renderer, const std::vector<HudFontTextFragment>& fragments,
                                const double* projection, float scale, bool legacy,
                                const std::array<float, 3>& wave_color = {1.0f, 1.0f, 1.0f});
bool hud_gl_draw_line_pair(OpenDripHudGl& renderer, const std::array<float, 4>& first,
                           const std::array<float, 4>& second, const OpenDripHudColor& color,
                           const double* projection, const double* model, bool force_unit_width);
bool hud_gl_draw_arrows(OpenDripHudGl& renderer, const std::vector<FireballWarningArrow>& arrows,
                                 const double* projection);
int hud_gl_draw_window_frame(OpenDripHudGl& renderer, const OpenDripHudGlFrameV1& frame, GlBlurWork& work,
                             int width, int height, int32_t (*query_scene_texture)(void*), bool legacy_client,
                             const GlClearColorCache* clear_color_cache = nullptr,
                             const GlTextureCache* texture_cache = nullptr,
                             const HudRasterCache* raster_cache = nullptr);

}
