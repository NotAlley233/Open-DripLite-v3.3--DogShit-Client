#pragma once

#include <opendrip/jvm.h>

#include "../../modules/visual/chat_panel_composer.hpp"
#include "../../modules/visual/chat_panel_outbox.hpp"
#include "../../modules/visual/chat_panel_records.hpp"

#include <array>
#include <optional>

namespace opendrip {

struct HudFontState;
class HudScissorState;

inline constexpr char hud_panel_badge_marker[] = "\xff";

inline uint32_t hud_panel_accent_argb(const OpenDripJvmHudUnreadV1& unread) {
    const auto red = static_cast<uint32_t>(unread.icon_red * 255.0f);
    const auto green = static_cast<uint32_t>(unread.icon_green * 255.0f);
    const auto blue = static_cast<uint32_t>(unread.icon_blue * 255.0f);
    return 0xff000000U | (red << 16) | (green << 8) | blue;
}

struct HudPanel {
    OpenDripJvmHudUnreadV1 unread{sizeof(OpenDripJvmHudUnreadV1), 0, 0.5f, 0.0f, 0.8f, 0.8f, 0.8f, 0, 0};
    std::optional<bool> enabled_override;
    bool show_unread = true;
    OpenDripJvmHudPanelCountV1 status{};
    HudPanelRecords records;
    HudPanelRecords local_records;
    HudPanelOutbox outbox;
    std::optional<uint8_t> border_state;
    std::optional<bool> inbox_list_available;
    float text_scale = 1.0f;
    float scroll_offset = 0.0f;
    float scroll_limit = 0.0f;
    bool byte_input = false;
    bool local_messages = false;

    HudPanelComposer& composer() noexcept { return byte_input ? byte_composer_ : utf8_composer_; }
    const HudPanelComposer& composer() const noexcept { return byte_input ? byte_composer_ : utf8_composer_; }

    void clear_drafts() noexcept {
        utf8_composer_.open();
        byte_composer_.open();
    }

    bool enabled(bool main_hud) const noexcept {
        return enabled_override.value_or(main_hud);
    }

    bool uses_local_messages() const noexcept {
        return local_messages && !byte_input && !outbox.native_mode && !inbox_list_available;
    }

    HudPanelRecords& display_records() noexcept { return uses_local_messages() ? local_records : records; }
    const HudPanelRecords& display_records() const noexcept { return uses_local_messages() ? local_records : records; }

    bool has_list() const noexcept {
        if (inbox_list_available) {
            return *inbox_list_available;
        }
        return uses_local_messages() || unread.records_available || status.available ||
               records.available() || border_state.has_value();
    }

    std::optional<uint32_t> unread_count() const noexcept {
        if (!has_list()) {
            return std::nullopt;
        }
        const auto fallback = !uses_local_messages() && unread.records_available ? unread.unread_count : 0U;
        return display_records().unread_count().value_or(fallback);
    }

    float body_text_size() const noexcept {
        return (8.0f * text_scale) / unread.panel_scale;
    }

private:
    HudPanelComposer utf8_composer_;
    HudPanelComposer byte_composer_{true};
};

inline OpenDripHudRow hud_panel_frame(float width, float height, float margin, bool right_anchor) {
    const float x = right_anchor ? (width - 300.0f) - margin : margin;
    return {x, (height - 200.0f) - margin, 300.0f, 200.0f, 5.0f, 1, 1, 0};
}

inline std::array<float, 4> hud_panel_history_clip(const OpenDripHudRow& frame, float margin, float line_height) {
    return {frame.x + margin, frame.y + margin,
            frame.width - (margin + margin), (-margin - margin) + (frame.height - (line_height + margin))};
}

inline float hud_panel_composer_x(float text_x, float prefix_width, float shift) {
    return (text_x + prefix_width) + shift;
}

struct HudPanelUnreadSeparator {
    float caption_y;
    float message_y;
};

inline HudPanelUnreadSeparator hud_panel_unread_separator(float row_y, float line_height) {
    // The native layout positions both groups from the divider's rounded y coordinate.
    const float divider_y = row_y + line_height;
    return {((divider_y - 1.0f) - line_height) + 0.5f, divider_y + 2.0f};
}

bool draw_open_hud_panel(OpenDripHudGl& renderer, HudPanel& panel, const OpenDripJvmHudSettingsV1& settings,
                         float width, float height, uint64_t wall_millis, const double* projection,
                         const std::array<int, 2>& frame_size, bool legacy,
                         HudFontState& font_state, HudScissorState& scissor);

}
