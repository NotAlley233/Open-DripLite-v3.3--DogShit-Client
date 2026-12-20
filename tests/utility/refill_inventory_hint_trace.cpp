#include "modules/utility/refill_inventory_hint.hpp"

#include <cstring>
#include <iostream>

namespace {

float scalar(uint32_t word) {
    float value;
    std::memcpy(&value, &word, sizeof(value));
    return value;
}

uint32_t bits(float value) {
    uint32_t word;
    std::memcpy(&word, &value, sizeof(word));
    return word;
}

}

int main() {
    using opendrip::HudInventoryHintCategory;
    opendrip::HudInventoryHintCounts counts{};
    bool enabled;
    uint64_t now;
    uint32_t half_width, half_height, text_width;
    while (std::cin >> enabled >> counts.hotbar_first >> counts.hotbar_second >>
           counts.inventory_first >> counts.inventory_second >> now >> half_width >> half_height >> text_width) {
        const auto category = opendrip::choose_hud_inventory_hint(enabled, counts);
        opendrip::HudInventoryHintLayout layout{};
        if (category != HudInventoryHintCategory::none) {
            layout = opendrip::layout_hud_inventory_hint(scalar(half_width), scalar(half_height), scalar(text_width), now);
        }
        std::cout << static_cast<unsigned>(category) << ' ' << bits(layout.x) << ' '
                  << bits(layout.y) << ' ' << layout.argb << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
