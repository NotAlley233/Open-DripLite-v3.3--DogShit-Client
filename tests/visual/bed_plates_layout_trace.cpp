#include "modules/visual/bed_plates_layout.hpp"

#include <array>
#include <iomanip>
#include <iostream>
#include <limits>

namespace {

constexpr std::string_view unprotected = "Fixture label";

float text_width(std::string_view text, float size) {
    if (text == unprotected) {
        return size == 11.0f ? 30.0f : 44.0f;
    }
    return text.empty() ? 0.0f : 50.0f;
}

void write_text(const opendrip::BedLabelLayoutText& text) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::cout << " text ";
    if (text.text.empty()) std::cout << '-';
    for (const auto ch : text.text) {
        const auto byte = static_cast<unsigned char>(ch);
        std::cout << digits[byte >> 4] << digits[byte & 15];
    }
    std::cout << ' ' << text.x << ' ' << text.y << ' ' << text.size << ' ' << text.argb;
}

}

int main() {
    constexpr opendrip::BedLabelLayoutMetrics metrics{7.125f, 12.0f, 10.8984375f, text_width};
    std::cout << std::setprecision(std::numeric_limits<float>::max_digits10);
    opendrip::BedLabelLayoutOptions options{false, false, unprotected};
    opendrip::BedLabelView view{};
    opendrip::BedLabel bed;
    while (std::cin >> options.show_distance >> options.alternate_background >> view.eye_offset >>
           view.width >> view.height) {
        for (auto& coordinate : bed.position) std::cin >> coordinate;
        for (auto& coordinate : view.position) std::cin >> coordinate;
        for (auto& value : view.model_view) std::cin >> value;
        for (auto& value : view.projection) std::cin >> value;
        std::size_t count = 0;
        std::cin >> count;
        bed.materials.resize(count);
        for (auto& material : bed.materials) std::cin >> material.category >> material.argb;
        if (!std::cin) return 1;

        const auto layout = opendrip::layout_bed_label(bed, view, options, metrics);
        if (!layout) {
            std::cout << "0\n";
            continue;
        }
        std::cout << '1';
        if (layout->distance) write_text(*layout->distance);
        if (layout->unprotected) write_text(*layout->unprotected);
        for (const auto& glyph : layout->materials) {
            std::cout << " symbol " << static_cast<unsigned>(glyph.glyph) << ' ' << glyph.x << ' ' <<
                         glyph.y << ' ' << glyph.size << ' ' << glyph.argb;
        }
        const auto& box = layout->background;
        std::cout << " box " << box.x << ' ' << box.y << ' ' << box.width << ' ' << box.height << ' ' << box.radius;
        for (const auto component : box.rgba) std::cout << ' ' << component;
        for (const auto component : box.outline_rgba) std::cout << ' ' << component;
        std::cout << ' ' << box.outline_width << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
