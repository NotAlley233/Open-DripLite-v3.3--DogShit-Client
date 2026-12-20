#include "notifications.hpp"

#include <cmath>
#include <new>
#include <stdexcept>

#include "hud_font_metrics.hpp"
#include "hud_list_internal.hpp"

namespace opendrip {
namespace {

constexpr float text_inset = 5.0f;
constexpr float row_height = 25.0f;
constexpr float row_advance = 30.0f;
constexpr double pi = 3.141592653589793;

OpenDripHudColor notice_color(uint32_t kind, const OpenDripHudColor& accent) {
    switch (kind) {
        case 0x074a79e4: return {1, 0, 0, 1};
        case 0x3472a2e5: return {0, 1, 0, 1};
        case 0x19b0e80d: return {1, 0.85f, 0, 1};
        default: return {accent.red, accent.green, accent.blue, 1};
    }
}

uint32_t text_channel(float channel) {
    // CVTTSS2SI into a 64-bit register contributes zero in its low 32
    // bits on an out-of-range conversion. Keep the sample's unmasked OR.
    constexpr float int64_limit = 0x1p63f;
    const float scaled = channel * 255.0f;
    return scaled >= -int64_limit && scaled < int64_limit
               ? static_cast<uint32_t>(static_cast<int64_t>(scaled))
               : 0;
}

float countdown_ease(uint64_t now, const OpenDripHudNotice& notice) {
    if (now < notice.countdown_started_ms) {
        return 0.0f;
    }
    // A zero-duration notice has no finite progress curve. Treat it as already
    // elapsed so the public row builder keeps every coordinate finite.
    if (notice.duration_ms == 0) {
        return 1.0f;
    }
    const float elapsed = static_cast<float>(now - notice.countdown_started_ms);
    const float ratio = elapsed / static_cast<float>(notice.duration_ms);
    return static_cast<float>(std::sin((static_cast<double>(ratio) * pi) * 0.5));
}

void make_rows(const OpenDripHudNoticesV1& input, const OpenDripHudNotice& notice,
               bool expired, const HudNoticeClock& clock, float& y, OpenDripHudNoticeRows& row) {
    const float line = input.line_height + 2.5f;
    float width = (notice.message ? notice.message_width : 0.0f) + 10.0f;
    if (notice.glyph != ' ') {
        width += notice.glyph_width + notice_glyph_gap;
    }
    float x = (input.viewport_width - width) - 10.0f;
    const float eased = hud_ease(clock() - notice.animation_started_ms, notice_transition_ms);
    if (eased <= 1.0f) {
        x = input.viewport_width - ((width + 10.0f) * (expired ? 1.0f - eased : eased));
    }
    if (notice.title) {
        y -= (expired || eased > 1.0f) ? line : line * eased;
    }

    const auto color = notice_color(notice.kind, input.accent);
    const float height = notice.title ? row_height + line : row_height;
    row = {};
    row.background = {x, y, width, height, 5.0f, 1, 1, 0};
    row.glyph = notice.glyph;
    if (notice.title) {
        row.title = {notice.title, text_inset, text_inset, notice_text_size, hud_notice_argb(color)};
    }
    row.message = {notice.message, text_inset, notice.title ? line + text_inset : text_inset,
                   notice_text_size, 0xffd6d6d6U};

    const float inside = width - 10.0f;
    const float countdown = countdown_ease(clock(), notice);
    const float fraction = expired ? 0.0f : 1.0f - countdown;
    const float fill = fraction * inside;
    const float progress_width = 2.5f > fill ? 2.5f : fill;
    const float progress_x = (x + text_inset) + (inside - progress_width);
    const float progress_y = (height + y) - text_inset;
    row.progress = {progress_x, progress_y, progress_width, 2.5f, 1.5f, 1, 0, 1};
    row.progress_color = color;
    y -= !expired && eased < 1.0f ? row_advance * eased : row_advance;
}

template <typename Prepare>
size_t build_rows(const OpenDripHudNoticesV1& input, HudNoticeClock clock, OpenDripHudNoticeRows* rows,
                  const Prepare& prepare) {
    size_t count = 0;
    float y = (input.viewport_height - 10.0f) - row_height;
    for (size_t index = input.notice_count; index != 0;) {
        auto& notice = input.notices[--index];
        if (notice_removed(notice, clock())) {
            continue;
        }
        const uint64_t expiration_sample = clock();
        const uint64_t end = notice.countdown_started_ms + notice.duration_ms;
        const bool expired = expiration_sample > end;
        if (expired && !notice.expiring) {
            notice.expiring = 1;
            notice.animation_started_ms = expiration_sample;
        }
        prepare(index, notice);
        make_rows(input, notice, expired, clock, y, rows[count++]);
    }
    return count;
}

}

uint32_t hud_notice_argb(const OpenDripHudColor& color) noexcept {
    return 0xff000000U | (text_channel(color.red) << 16) |
           (text_channel(color.green) << 8) | text_channel(color.blue);
}

void HudNoticeRows::rebuild(HudNoticeQueue& queue, float logical_width, float logical_height, HudNoticeClock clock,
                            const OpenDripHudColor& accent) noexcept {
    try {
        const auto& entries = queue.entries();
        std::vector<OpenDripHudNotice> notices;
        std::vector<TextOwner> text_owners;
        std::vector<OpenDripHudNoticeRows> rows(entries.size());
        notices.reserve(entries.size());
        text_owners.reserve(entries.size());
        for (const auto& entry : entries) {
            notices.push_back(entry.state);
        }
        const auto prepare = [&](size_t index, OpenDripHudNotice& notice) {
            const auto& entry = entries[index];
            text_owners.push_back({entry.title, entry.message});
            notice.title = entry.title ? entry.title->c_str() : nullptr;
            notice.message = entry.message ? entry.message->c_str() : nullptr;
            notice.message_width = entry.message ? hud_text_width(*entry.message, notice_text_size) : 0.0f;
            notice.glyph_width = notice.glyph == ' ' ? 0.0f : hud_icon_width(notice.glyph, notice_glyph_size);
        };

        const OpenDripHudNoticesV1 input{sizeof(input), 0, logical_width, logical_height,
                                        hud_text_line_height(notice_text_size), accent, notices.data(),
                                        notices.size()};
        rows.resize(build_rows(input, clock, rows.data(), prepare));
        for (size_t index = 0; index < notices.size(); ++index) {
            queue.write_animation(index, notices[index]);
        }
        text_owners_.swap(text_owners);
        rows_.swap(rows);
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
}

void HudNoticeRows::clear() noexcept {
    rows_.clear();
    text_owners_.clear();
}

}

int opendrip_build_hud_notices(const OpenDripHudNoticesV1* input, OpenDripHudNoticeRows* rows,
                               size_t capacity, size_t* count) {
    if (!input || !count || input->size != sizeof(*input) || capacity < input->notice_count ||
        (input->notice_count && (!rows || !input->notices))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    *count = opendrip::build_rows(*input, input->frame_ms, rows, [](size_t, OpenDripHudNotice&) {});
    return OPENDRIP_OK;
}
