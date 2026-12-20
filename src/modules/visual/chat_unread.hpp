#pragma once

#include <opendrip/hud.h>

#include <optional>

namespace opendrip {

struct HudUnreadLayout {
    OpenDripHudRow mask{};
    float text_x = 0;
    float text_y = 0;
};

class HudUnreadBadge {
public:
    bool observe(std::optional<uint32_t> count, bool panel_open, uint64_t now_ms);
    std::optional<uint64_t> started_ms() const { return started_ms_; }
    // Build geometry for a visible observation.
    HudUnreadLayout layout(uint64_t now_ms, float viewport_height, float left_offset,
                           float icon_width, float text_width, float line_height) const;
    static float text_size(float panel_scale) { return panel_scale > 1.0f ? 7.0f * panel_scale : 7.0f; }

private:
    std::optional<uint64_t> started_ms_;
};

}
