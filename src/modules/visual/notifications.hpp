#pragma once

#include <opendrip/hud_notice.h>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace opendrip {

inline constexpr uint64_t notice_transition_ms = 500;
inline constexpr float notice_text_size = 7.0f;
inline constexpr float notice_glyph_size = 8.0f;
inline constexpr float notice_glyph_gap = 3.0f;

uint32_t hud_notice_argb(const OpenDripHudColor& color) noexcept;

inline float hud_notice_message_x(float row_x, float inset, float glyph_advance, bool batched) noexcept {
    // The immediate path advances the local coordinate. The batch advances the positioned text.
    return batched ? (row_x + inset) + glyph_advance : row_x + (inset + glyph_advance);
}

inline bool notice_removed(const OpenDripHudNotice& notice, uint64_t now_ms) {
    return now_ms >= notice.countdown_started_ms + notice.duration_ms + notice_transition_ms;
}

class HudNoticeClock {
public:
    using ReadMillis = uint64_t (*)(void*) noexcept;

    constexpr HudNoticeClock(uint64_t fixed_ms) noexcept : fixed_ms_(fixed_ms) {}
    constexpr HudNoticeClock(ReadMillis read, void* context) noexcept : read_(read), context_(context) {}

    uint64_t operator()() const noexcept { return read_ ? read_(context_) : fixed_ms_; }

private:
    uint64_t fixed_ms_ = 0;
    ReadMillis read_ = nullptr;
    void* context_ = nullptr;
};

class HudNoticeQueue {
public:
    // Published rows can share these strings across queue changes.
    struct Entry {
        std::shared_ptr<const std::string> title;
        std::shared_ptr<const std::string> message;
        OpenDripHudNotice state;
    };

    void push(const OpenDripHudNoticeEventV1& event, HudNoticeClock clock);
    void push_roster_change(std::string_view name, bool added, bool lowercase, HudNoticeClock clock);
    void set_status(const OpenDripHudStatusV1* status);
    void collect_module_change(const char* name, bool enabled, bool lowercase);
    void flush_pending(HudNoticeClock clock, bool lowercase);
    void prune(HudNoticeClock clock);
    const std::vector<Entry>& entries() const { return entries_; }
    void write_animation(size_t index, const OpenDripHudNotice& state) noexcept;

private:
    struct ModuleChanges {
        std::optional<std::string> first_name;
        size_t count = 0;
    };

    struct StatusSource {
        uint32_t state;
        std::array<std::optional<std::string>, 4> messages;
    };

    void flush_status(HudNoticeClock clock, bool lowercase);
    void flush_module_changes(HudNoticeClock clock, bool lowercase);

    std::vector<Entry> entries_;
    ModuleChanges enabled_changes_;
    ModuleChanges disabled_changes_;
    std::optional<StatusSource> status_;
    bool initial_sent_ = false;
};

class HudNoticeRows {
public:
    void rebuild(HudNoticeQueue& queue, float logical_width, float logical_height, HudNoticeClock clock,
                 const OpenDripHudColor& accent) noexcept;
    void clear() noexcept;
    const std::vector<OpenDripHudNoticeRows>& rows() const noexcept { return rows_; }

private:
    struct TextOwner {
        std::shared_ptr<const std::string> title;
        std::shared_ptr<const std::string> message;
    };

    std::vector<TextOwner> text_owners_;
    std::vector<OpenDripHudNoticeRows> rows_;
};

}
