#pragma once

#include "hud_fps.hpp"

#include <optional>

namespace opendrip {

inline constexpr uint8_t hud_header_badge_glyph = 0x3b;
inline constexpr float hud_header_badge_size = 11.5f;
inline constexpr float hud_header_title_size = 10.0f;
inline constexpr float hud_header_detail_size = 9.0f;

struct HudHeader {
    bool badge = false;
    const char* title = nullptr;
    const char* version = nullptr;
};

struct HudHeaderMetrics {
    std::optional<float> badge_width;
    std::optional<float> title_width;
    std::optional<float> detail_width;
    float title_line_height;
    float detail_line_height;
};

struct HudHeaderLayout {
    OpenDripHudRow badge{};
    OpenDripHudRow title{};
    float badge_y = 0;
    float title_y = 0;
    float detail_x = 0;
    float detail_y = 0;
    float advance = 0;
};

HudHeaderLayout layout_hud_header(const HudHeaderMetrics& metrics, bool rounded);

struct HudTopRows {
    HudHeader header;
    HudHeaderLayout layout;
    FpsRow fps{};
    uint32_t accent = 0;
};

HudTopRows layout_hud_top_rows(HudHeader header, std::string_view fps_label, bool rounded, uint32_t accent);

}
