#include "modules/visual/chat_panel_count.hpp"

#include <cstring>
#include <iostream>

namespace {

uint32_t bits(float value) {
    uint32_t word;
    std::memcpy(&word, &value, sizeof(word));
    return word;
}

float number(uint32_t word) {
    float value;
    std::memcpy(&value, &word, sizeof(value));
    return value;
}

}

int main() {
    for (bool panel_open; std::cin >> panel_open;) {
        bool available;
        int32_t count, anchor;
        uint32_t scale, text_scale, width, height, text_width, marker_width, line;
        if (!(std::cin >> available >> count >> anchor >> scale >> text_scale >> width >> height
                       >> text_width >> marker_width >> line)) {
            return 1;
        }
        const opendrip::HudPanelCountMetrics metrics{
            number(scale), number(text_scale), number(width), number(height),
            number(text_width), number(marker_width), number(line), anchor,
        };
        const auto layout = opendrip::layout_hud_panel_count(
            panel_open, available ? std::optional{count} : std::nullopt, metrics);
        const auto& row = layout.mask;
        std::cout << layout.visible << ' ' << layout.clear_left_offset << ' '
                  << bits(row.x) << ' ' << bits(row.y) << ' ' << bits(row.width) << ' '
                  << bits(row.height) << ' ' << bits(row.radius) << ' '
                  << unsigned(row.all_corners) << ' ' << unsigned(row.ordinary_mask) << ' '
                  << unsigned(row.post_color) << ' '
                  << bits(layout.text_x) << ' ' << bits(layout.marker_x) << ' ' << bits(layout.text_y) << ' '
                  << layout.high_text_scale << ' '
                  << (layout.visible ? bits(opendrip::hud_panel_count_text_size) : 0) << ' '
                  << (layout.visible ? opendrip::hud_panel_count_label_argb : 0) << ' '
                  << (layout.visible ? opendrip::hud_panel_count_marker_argb : 0) << '\n';
    }
}
