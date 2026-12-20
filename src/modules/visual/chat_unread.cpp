#include "chat_unread.hpp"

#include "hud_ease.hpp"

namespace opendrip {

bool HudUnreadBadge::observe(std::optional<uint32_t> count, bool panel_open, uint64_t now_ms) {
    if (panel_open || !count) {
        return false;
    }
    if (!*count) {
        started_ms_.reset();
        return false;
    }
    if (!started_ms_) {
        started_ms_ = now_ms;
    }
    return true;
}

HudUnreadLayout HudUnreadBadge::layout(uint64_t now_ms, float viewport_height, float left_offset,
                                      float icon_width, float text_width, float line_height) const {
    float width = (text_width + icon_width) + 2.5f;
    width += 5.0f;
    width += 5.0f;
    const float height = line_height + 5.0f;
    const uint64_t elapsed = now_ms - *started_ms_;
    constexpr uint64_t entrance_ms = 500;
    float x = 5.0f + left_offset;
    if (elapsed <= entrance_ms) {
        x -= (10.0f + width) * (1.0f - hud_ease(elapsed, entrance_ms));
    }
    const float y = (viewport_height - height) - 5.0f;
    return {{x, y, width, height, height / 3.0f, 1, 0, 0},
            (icon_width + 2.5f) + 5.0f, ((height - 1.0f) - line_height) * 0.5f};
}

}
