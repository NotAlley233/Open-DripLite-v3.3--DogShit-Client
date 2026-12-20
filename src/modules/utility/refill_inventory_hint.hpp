#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace opendrip {

inline constexpr float hud_inventory_hint_text_size = 10.0f;

enum class HudInventoryHintCategory { none, first, second };

struct HudInventoryHintCounts {
    int32_t hotbar_first;
    int32_t hotbar_second;
    int32_t inventory_first;
    int32_t inventory_second;
};

struct HudInventoryHint {
    std::optional<HudInventoryHintCounts> counts;
    std::string first_label;
    std::string second_label;
    std::optional<std::string> watched_effect_substring;
    bool watched = false;
};

struct HudInventoryHintLayout {
    float x;
    float y;
    uint32_t argb;
};

HudInventoryHintCategory choose_hud_inventory_hint(bool enabled, const HudInventoryHintCounts& counts) noexcept;
// Local extension: the refill warning only hides the watched inventory hint.
inline bool hud_inventory_hint_visible(bool refill_enabled, bool warning, bool watched) noexcept {
    return !refill_enabled || warning || !watched;
}
HudInventoryHintLayout layout_hud_inventory_hint(float half_width, float half_height, float text_width,
                                                 uint64_t now_ms) noexcept;

}
