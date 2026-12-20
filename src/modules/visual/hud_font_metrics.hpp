#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace opendrip {

struct HudIconMetric {
    uint8_t glyph;
    int atlas_x, atlas_y;
    int width, height;
    int horizontal_offset, vertical_offset;
    int advance;
};

struct HudIconBounds {
    float x, y, width, height;
};

inline constexpr int hud_icon_atlas_size = 512;

float hud_text_width(std::string_view text, float size) noexcept;
float hud_panel_text_width(std::string_view text, float size) noexcept;
float hud_formatted_text_width(std::string_view text, float size) noexcept;
float hud_text_line_height(float size) noexcept;
const HudIconMetric& hud_icon_metric(uint8_t glyph) noexcept;
HudIconBounds hud_icon_bounds(uint8_t glyph, float size) noexcept;
float hud_icon_width(uint8_t glyph, float size) noexcept;
uint8_t hud_icon_glyph(uint8_t glyph) noexcept;

class HudTextWidthCache {
public:
    // The render phases use one font across callbacks that take plain function pointers.
    class Scope {
    public:
        explicit Scope(HudTextWidthCache& cache) noexcept;
        ~Scope();
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

    private:
        HudTextWidthCache* previous_;
    };

    void advance_phase6() noexcept;

private:
    friend float hud_text_width(std::string_view, float) noexcept;
    friend float hud_panel_text_width(std::string_view, float) noexcept;
    friend float hud_formatted_text_width(std::string_view, float) noexcept;

    using Measure = float (*)(std::string_view, float) noexcept;
    static float measure(std::string_view text, float size, bool formatted, Measure uncached) noexcept;
    static thread_local HudTextWidthCache* active_;

    struct Entry {
        float width;
        uint8_t age;
    };
    std::unordered_map<uint64_t, Entry> widths_;
};

class HudTextRun {
public:
    HudTextRun(std::string_view text, float size) noexcept;

    // Yields the immediate drawing path's glyph and its scaled horizontal pen position.
    bool next(uint8_t& glyph, float& x) noexcept;

private:
    std::string_view text_;
    float scale_;
    float pen_ = 0.0f;
};

inline constexpr std::size_t hud_text_batch_capacity = 9999;

class HudBatchTextRun {
public:
    HudBatchTextRun(std::string_view text, float size, std::size_t& remaining) noexcept;
    bool next(uint8_t& byte, float& x) noexcept;

private:
    std::string_view text_;
    float scale_;
    float pen_ = 0.0f;
};

bool hud_batch_glyph_visible(uint8_t byte) noexcept;

class HudPanelTextRun {
public:
    HudPanelTextRun(std::string_view text, uint32_t argb, std::size_t* remaining = nullptr) noexcept;
    bool next(uint8_t& glyph, float& pen, std::array<float, 4>& rgba) noexcept;

private:
    friend float hud_panel_text_width(std::string_view text, float size) noexcept;
    bool next_glyph(uint8_t& glyph, uint8_t& following) noexcept;
    std::string_view text_;
    std::size_t* remaining_;
    std::array<float, 4> initial_color_;
    std::array<float, 4> color_;
    float pen_ = 0.0f;
    bool escaped_ = false;
};

enum class HudTextColorCodes { section, section_and_rgb };

class HudFormattedTextRun {
public:
    HudFormattedTextRun(std::string_view text, float size, const std::array<float, 3>& color,
                        HudTextColorCodes color_codes = HudTextColorCodes::section_and_rgb) noexcept;
    bool next(uint8_t& glyph, float& x, std::array<float, 3>& color) noexcept;
    float width() const noexcept;
    bool has_color_override() const noexcept { return has_color_override_; }

private:
    std::string_view text_;
    std::array<float, 3> color_;
    float scale_;
    HudTextColorCodes color_codes_;
    float pen_ = 0.0f;
    bool palette_code_ = false;
    bool rgb_code_ = false;
    bool has_color_override_ = false;
    std::optional<std::string> hex_;
};

}
