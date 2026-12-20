#include "refill_inventory_hint.hpp"

namespace opendrip {

HudInventoryHintCategory choose_hud_inventory_hint(bool enabled, const HudInventoryHintCounts& counts) noexcept {
    if (!enabled) {
        return HudInventoryHintCategory::none;
    }
    if (counts.inventory_second > 0 && counts.hotbar_second <= 2) {
        return HudInventoryHintCategory::second;
    }
    if (counts.inventory_first > 0 && counts.hotbar_first <= 2) {
        return HudInventoryHintCategory::first;
    }
    return HudInventoryHintCategory::none;
}

HudInventoryHintLayout layout_hud_inventory_hint(float half_width, float half_height, float text_width,
                                                 uint64_t now_ms) noexcept {
    const auto phase = static_cast<uint32_t>((now_ms % 500) / 2);
    const uint32_t red = (0U - phase) & 0xffU;
    return {half_width * 0.5f - text_width * 0.5f,
            (half_height * 0.5f + 25.0f) + 5.0f,
            0xff110000U | (red << 16)};
}

}
