#include "modules/visual/hud_font_metrics.hpp"

#include <cstring>
#include <iostream>
#include <string>

namespace {

constexpr uint32_t history_color = 0x80123456u;

uint32_t bits(float value) {
    uint32_t result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

std::string decode(const std::string& hex) {
    std::string result;
    for (std::size_t offset = 0; offset + 1 < hex.size(); offset += 2) {
        result.push_back(static_cast<char>(std::stoul(hex.substr(offset, 2), nullptr, 16)));
    }
    return result;
}

int trace_width_cache() {
    opendrip::HudTextWidthCache cache;
    const opendrip::HudTextWidthCache::Scope scope(cache);
    std::string operation;
    while (std::cin >> operation) {
        if (operation == "phase6") {
            unsigned count;
            if (!(std::cin >> count)) {
                return 1;
            }
            for (unsigned index = 0; index < count; ++index) {
                cache.advance_phase6();
            }
            continue;
        }

        float size;
        std::string hex;
        if (!(std::cin >> size >> hex)) {
            return 1;
        }
        const auto text = decode(hex);
        if (operation == "raw") {
            std::cout << bits(opendrip::hud_text_width(text, size)) << '\n';
        } else if (operation == "panel") {
            std::cout << bits(opendrip::hud_panel_text_width(text, size)) << '\n';
        } else if (operation == "formatted") {
            std::cout << bits(opendrip::hud_formatted_text_width(text, size)) << '\n';
        } else {
            return 1;
        }
    }
    return std::cin.eof() ? 0 : 1;
}

}

int main(int argc, char** argv) {
    const std::string_view mode = argc >= 2 ? argv[1] : "";
    if (mode == "width-cache") {
        return trace_width_cache();
    }
    const bool history_rows = mode == "history-batch-rows";
    const bool history_batch = history_rows || mode == "history-batch";
    const bool history_immediate = mode == "history-immediate";
    const bool shared_batch = mode == "batch-rows" || history_rows;
    std::size_t shared_remaining = argc == 3 ? std::stoul(argv[2]) : opendrip::hud_text_batch_capacity;
    float size;
    unsigned icon;
    std::string hex;
    while (std::cin >> size >> icon >> hex) {
        if (mode == "icon-bounds") {
            const auto bounds = opendrip::hud_icon_bounds(static_cast<uint8_t>(icon), size);
            std::cout << bits(bounds.x) << ' ' << bits(bounds.y) << ' '
                      << bits(bounds.width) << ' ' << bits(bounds.height) << '\n';
            continue;
        }
        const auto text = decode(hex);
        if (history_batch || history_immediate) {
            std::size_t available = icon;
            auto& remaining = history_rows ? shared_remaining : available;
            opendrip::HudPanelTextRun run(text, history_color, history_batch ? &remaining : nullptr);
            if (history_immediate) {
                std::cout << bits(opendrip::hud_panel_text_width(text, size));
            }
            std::array<float, 4> rgba{};
            uint8_t glyph;
            float pen;
            while (run.next(glyph, pen, rgba)) {
                std::cout << ' ' << static_cast<unsigned>(glyph) << ' ' << bits(pen);
                for (float channel : rgba) {
                    std::cout << ' ' << bits(channel);
                }
            }
            if (history_batch) {
                std::cout << ' ' << remaining;
            }
            std::cout << '\n';
            continue;
        }
        if (mode == "batch" || shared_batch) {
            std::size_t available = icon;
            auto& remaining = shared_batch ? shared_remaining : available;
            opendrip::HudBatchTextRun run(text, size, remaining);
            std::cout << remaining;
            uint8_t byte;
            float x;
            while (run.next(byte, x)) {
                std::cout << ' ' << static_cast<unsigned>(byte) << ' ' << bits(x)
                          << ' ' << opendrip::hud_batch_glyph_visible(byte);
            }
            std::cout << '\n';
            continue;
        }
        if (mode == "formatted" || mode == "formatted-section") {
            std::array<float, 3> color{18.f / 255.f, 52.f / 255.f, 86.f / 255.f};
            const auto color_codes = mode == "formatted" ? opendrip::HudTextColorCodes::section_and_rgb
                                                         : opendrip::HudTextColorCodes::section;
            opendrip::HudFormattedTextRun run(text, size, color, color_codes);
            std::cout << bits(opendrip::hud_formatted_text_width(text, size));
            uint8_t glyph;
            float x;
            while (run.next(glyph, x, color)) {
                std::cout << ' ' << static_cast<unsigned>(glyph) << ' ' << bits(x)
                          << ' ' << bits(color[0]) << ' ' << bits(color[1]) << ' ' << bits(color[2]);
            }
            std::cout << '\n';
            continue;
        }
        const auto icon_byte = static_cast<uint8_t>(icon);
        std::cout << bits(opendrip::hud_text_width(text, size)) << ' '
                  << bits(opendrip::hud_text_line_height(size)) << ' '
                  << bits(opendrip::hud_icon_width(icon_byte, size)) << ' '
                  << static_cast<unsigned>(opendrip::hud_icon_glyph(icon_byte));
        opendrip::HudTextRun run(text, size);
        uint8_t glyph;
        float x;
        while (run.next(glyph, x)) {
            std::cout << ' ' << static_cast<unsigned>(glyph) << ' ' << bits(x);
        }
        std::cout << '\n';
    }
}
