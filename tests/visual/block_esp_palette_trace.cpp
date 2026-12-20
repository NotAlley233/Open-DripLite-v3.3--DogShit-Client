#include "modules/visual/block_esp_palette.hpp"

#include <cstring>
#include <iostream>

namespace {

std::uint32_t bits(float value) {
    std::uint32_t number;
    std::memcpy(&number, &value, sizeof(number));
    return number;
}

bool read_float(float& value) {
    std::uint32_t number;
    if (!(std::cin >> number)) {
        return false;
    }
    std::memcpy(&value, &number, sizeof(number));
    return true;
}

}

int main() {
    opendrip::BlockHighlightPalette palette;
    opendrip::BlockHighlightPaletteConfig config;
    while (std::cin >> config.mode >> config.span) {
        unsigned validation;
        if (!read_float(config.outline_width) || !(std::cin >> validation) || validation > 255) {
            return 1;
        }
        config.validation = static_cast<std::uint8_t>(validation);
        for (auto& color : config.colors) {
            unsigned enabled;
            if (!(std::cin >> enabled) || !read_float(color.rgb[0]) || !read_float(color.rgb[1]) ||
                !read_float(color.rgb[2])) {
                return 1;
            }
            color.enabled = enabled != 0;
        }
        const auto change = palette.tick(config);
        std::cout << change.rebuilt << ' ' << change.restart_scan << ' ' << change.invalidate_count;
        for (const auto& material : palette.materials()) {
            for (const auto component : material.rgba) {
                std::cout << ' ' << bits(component);
            }
            std::cout << ' ' << bits(material.height_override) << ' ' << bits(material.extent_override) << ' '
                      << material.separate_layer;
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
