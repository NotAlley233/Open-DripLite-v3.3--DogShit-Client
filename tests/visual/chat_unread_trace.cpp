#include "modules/visual/chat_unread.hpp"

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
    opendrip::HudUnreadBadge badge;
    for (int64_t count; std::cin >> count;) {
        bool open;
        uint64_t now_ms;
        uint32_t scale, height, offset, icon_width, body_width, line_height;
        if (!(std::cin >> open >> now_ms >> scale >> height >> offset >> icon_width >> body_width >> line_height)) {
            return 1;
        }
        const auto records = count >= 0 ? std::optional(static_cast<uint32_t>(count)) : std::nullopt;
        const bool visible = badge.observe(records, open, now_ms);
        opendrip::HudUnreadLayout layout;
        float text_size = 0;
        if (visible) {
            layout = badge.layout(now_ms, number(height), number(offset), number(icon_width),
                                  number(body_width), number(line_height));
            text_size = opendrip::HudUnreadBadge::text_size(number(scale));
        }
        const auto started = badge.started_ms();
        const auto& row = layout.mask;
        std::cout << visible << ' ' << started.has_value() << ' ' << started.value_or(0) << ' '
                  << bits(row.x) << ' ' << bits(row.y) << ' ' << bits(row.width) << ' ' << bits(row.height) << ' '
                  << bits(row.radius) << ' ' << bits(layout.text_x) << ' ' << bits(layout.text_y) << ' '
                  << bits(text_size) << '\n';
    }
}
