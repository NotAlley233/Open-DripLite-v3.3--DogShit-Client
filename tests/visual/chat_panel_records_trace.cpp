#include "modules/visual/chat_panel_records.hpp"
#include "modules/visual/hud_font_metrics.hpp"
#include "render/visual/chat_panel.hpp"
#include "render/visual/hud_gl_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>

namespace {

uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

float float_from_bits(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "scissor") {
        for (int width; std::cin >> width;) {
            int height, anchor;
            float scale, text_scale;
            if (!(std::cin >> height >> scale >> text_scale >> anchor)) {
                return 1;
            }
            const float half_width = width * 0.5f;
            const float half_height = height * 0.5f;
            const float margin = 5.0f / scale;
            const auto frame = opendrip::hud_panel_frame(half_width / scale, half_height / scale, margin, anchor == 1);
            const float line_height = opendrip::hud_text_line_height((8.0f * text_scale) / scale);
            const auto projection = opendrip::hud_pixel_projection(half_width, half_height);
            const auto clip = opendrip::hud_project_frame_clip(opendrip::hud_panel_history_clip(frame, margin, line_height),
                                                              scale, projection.data(), {width, height});
            std::cout << clip.x << ' ' << clip.y << ' ' << clip.width << ' ' << clip.height << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "frame-clip") {
        for (std::array<int, 2> frame_size; std::cin >> frame_size[0];) {
            float scale;
            std::array<float, 4> rectangle;
            if (!(std::cin >> frame_size[1] >> scale >> rectangle[0] >> rectangle[1] >> rectangle[2] >> rectangle[3])) {
                return 1;
            }
            const auto projection = opendrip::hud_pixel_projection(frame_size[0] * 0.5f, frame_size[1] * 0.5f);
            const auto clip = opendrip::hud_project_frame_clip(rectangle, scale, projection.data(), frame_size);
            std::cout << clip.x << ' ' << clip.y << ' ' << clip.width << ' ' << clip.height << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "composer-x") {
        for (float text_x; std::cin >> text_x;) {
            float shift, size;
            std::size_t cursor, anchor;
            std::string draft;
            if (!(std::cin >> shift >> size >> cursor >> anchor >> draft)) {
                return 1;
            }
            const std::string_view text = draft;
            const auto position = [&](std::size_t offset) {
                const float x = opendrip::hud_panel_composer_x(
                    text_x, opendrip::hud_text_width(text.substr(0, offset), size), shift);
                return float_bits(x);
            };
            std::cout << position(cursor) << ' ' << position(std::min(cursor, anchor)) << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "separator-y") {
        for (uint32_t row_y, height; std::cin >> row_y >> height;) {
            const auto separator = opendrip::hud_panel_unread_separator(float_from_bits(row_y),
                                                                       float_from_bits(height));
            std::cout << float_bits(separator.caption_y) << ' ' << float_bits(separator.message_y) << '\n';
        }
        return std::cin.eof() ? 0 : 1;
    }

    opendrip::HudPanelRecords records;
    for (char command; std::cin >> command;) {
        switch (command) {
            case 'P': {
                opendrip::HudPanelRecord record{};
                unsigned kind, accent;
                if (!(std::cin >> record.id >> record.title_argb >> kind >> accent >> record.title >> record.body)) {
                    return 1;
                }
                record.kind = static_cast<uint8_t>(kind);
                record.use_accent = static_cast<uint8_t>(accent);
                records.post(std::move(record));
                break;
            }
            case 'C': records.clear(); break;
            case 'R': records.mark_all_read(); break;
            case 'S': break;
            default: return 1;
        }
        const auto count = records.unread_count();
        std::cout << (count ? static_cast<int>(*count) : -1);
        for (const auto& record : records.entries()) {
            std::cout << ' ' << record.id << ' ' << record.title_argb << ' ' << unsigned(record.kind)
                      << ' ' << unsigned(record.use_accent) << ' ' << record.read
                      << ' ' << record.title << ' ' << record.body;
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
