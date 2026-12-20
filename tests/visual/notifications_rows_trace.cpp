#include "modules/visual/notifications.hpp"

#include <cmath>
#include <cstring>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

#include "modules/visual/hud_font_metrics.hpp"

namespace {

using opendrip::HudNoticeClock;
using opendrip::HudNoticeQueue;
using opendrip::HudNoticeRows;

constexpr float width = 320.0f;
constexpr float height = 180.0f;
constexpr OpenDripHudColor accent{0.2f, 0.4f, 0.6f, 0.25f};

void require(bool condition, const char* context) {
    if (!condition) {
        throw std::runtime_error(context);
    }
}

void push(HudNoticeQueue& queue, uint64_t now_ms, const char* title, const char* message, uint8_t glyph = ' ',
          uint32_t kind = 0, bool lowercase = false) {
    const OpenDripHudNoticeEventV1 event{sizeof(event), title, message, kind, glyph, lowercase};
    queue.push(event, now_ms);
}

void check_cpu_publication() {
    HudNoticeQueue queue;
    HudNoticeRows snapshot;
    push(queue, 1000, "TITLE", "MESSAGE", ':', 0, true);
    push(queue, 1000, nullptr, "Newest", '.', 0x3472a2e5);
    require(snapshot.rows().empty(), "queue insertion does not change the published rows");

    snapshot.rebuild(queue, width, height, 1500, accent);
    const auto& rows = snapshot.rows();
    require(rows.size() == 2 && rows[0].message.text && rows[1].title.text && rows[1].message.text &&
                std::string_view(rows[0].message.text) == "Newest" && std::string_view(rows[1].title.text) == "title" &&
                std::string_view(rows[1].message.text) == "message",
            "CPU update publishes newest-first rows with the queued text");
    const float glyph_width = opendrip::hud_icon_width('.', opendrip::notice_glyph_size);
    const float message_width = opendrip::hud_text_width("Newest", opendrip::notice_text_size);
    const float title_line = opendrip::hud_text_line_height(opendrip::notice_text_size) + 2.5f;
    require(rows[0].glyph == '.' && rows[1].glyph == ' ' &&
                std::fabs(rows[0].background.width - (message_width + 10.0f + glyph_width + 3.0f)) < 0.001f &&
                rows[0].background.y == height - 35.0f && rows[1].background.y == height - 65.0f - title_line &&
                rows[1].background.height == 25.0f + title_line,
            "CPU metrics determine icon width, title height, and row stacking");
    require(rows[0].progress_color.green == 1.0f && rows[1].progress_color.red == accent.red &&
                rows[1].progress_color.green == accent.green && rows[1].progress_color.blue == accent.blue &&
                rows[1].progress_color.alpha == 1.0f && rows[1].title.argb == 0xff336699U,
            "CPU update publishes kind and accent colors");
}

void check_snapshot_ownership() {
    HudNoticeQueue queue;
    HudNoticeRows snapshot;
    std::string title = "Title";
    std::string message = "Message";
    push(queue, 100, title.c_str(), message.c_str());
    title.assign("caller title");
    message.assign("caller message");

    const auto& entry = queue.entries().front();
    const std::weak_ptr<const std::string> title_owner = entry.title;
    const std::weak_ptr<const std::string> message_owner = entry.message;
    snapshot.rebuild(queue, width, height, 600, accent);
    require(snapshot.rows().size() == 1, "expected first published row");
    const auto& row = snapshot.rows().front();
    require(row.title.text == entry.title->c_str() && row.message.text == entry.message->c_str(),
            "snapshot shares the queued string allocations");

    const size_t capacity = queue.entries().capacity();
    for (size_t index = 0; index < capacity; ++index) {
        push(queue, 3600, nullptr, "Replacement");
    }
    require(queue.entries().capacity() > capacity, "queue reallocates after publication");
    queue.prune(3600);
    require(queue.entries().size() == capacity, "pruning removes the entry still referenced by a row");
    require(!title_owner.expired() && !message_owner.expired() && std::string_view(row.title.text) == "Title" &&
                std::string_view(row.message.text) == "Message",
            "published text survives queue reallocation and pruning");

    const std::weak_ptr<const std::string> replacement_owner = queue.entries().back().message;
    snapshot.rebuild(queue, width, height, 4100, accent);
    require(title_owner.expired() && message_owner.expired() && snapshot.rows().size() == capacity &&
                std::string_view(snapshot.rows().front().message.text) == "Replacement",
            "new publication replaces both rows and owners");
    queue.prune(7100);
    require(!replacement_owner.expired(), "the replacement row still owns its text after pruning");
    snapshot.clear();
    require(snapshot.rows().empty() && replacement_owner.expired(), "clear releases published rows and owners");
}

void check_nullable_text() {
    HudNoticeQueue queue;
    HudNoticeRows snapshot;
    const OpenDripHudStatusV1 status{sizeof(status), 0, nullptr, nullptr, nullptr, nullptr};
    queue.set_status(&status);
    queue.flush_pending(1000, false);
    push(queue, 1000, nullptr, "", '.', 0x3472a2e5);
    push(queue, 1000, "", "", '.');

    snapshot.rebuild(queue, width, height, 1500, accent);
    const auto& rows = snapshot.rows();
    require(rows.size() == 3, "state 0 with a null message still publishes a row");
    require(rows[0].title.text && !*rows[0].title.text && rows[0].glyph == ' ' &&
                rows[0].background.height > rows[1].background.height && !rows[1].title.text &&
                !rows[2].title.text && rows[1].glyph == '.' && rows[2].glyph == '.',
            "empty title keeps title geometry and suppresses the glyph");
    require(rows[1].message.text && !*rows[1].message.text && !rows[2].message.text &&
                rows[1].background.width == rows[2].background.width,
            "empty and null messages keep separate pointers with the same blank geometry");
}

void check_animation() {
    HudNoticeQueue queue;
    HudNoticeRows snapshot;
    push(queue, 1000, nullptr, "Countdown");
    const auto sample = [&](uint64_t now_ms) -> const OpenDripHudNoticeRows& {
        snapshot.rebuild(queue, width, height, now_ms, accent);
        require(snapshot.rows().size() == 1, "animation keeps a row until its removal deadline");
        return snapshot.rows().front();
    };
    const auto& state = queue.entries().front().state;
    require(sample(1000).background.x == width, "entry begins at the right viewport edge");
    const float entering_x = sample(1250).background.x;
    const auto& entered = sample(1500);
    const float resting_x = entered.background.x;
    const float full_progress = entered.progress.width;
    require(width > entering_x && entering_x > resting_x, "entry moves toward its resting position");
    require(sample(2500).progress.width < full_progress, "countdown shortens the progress bar");
    require(sample(4000).background.x == resting_x && !state.expiring && state.animation_started_ms == 1000,
            "exact countdown endpoint retains the entry animation state");
    const auto& expiring = sample(4001);
    require(expiring.background.x == resting_x && expiring.progress.width == 2.5f && state.expiring &&
                state.animation_started_ms == 4001,
            "first sampled frame after countdown starts exit and writes state to the queue");
    const float exiting_x = sample(4251).background.x;
    require(resting_x < exiting_x && exiting_x < width && state.animation_started_ms == 4001,
            "later samples advance the exit without resetting its start");

    snapshot.rebuild(queue, width, height, 4500, accent);
    require(snapshot.rows().empty() && queue.entries().size() == 1,
            "removal deadline clears the row before independent queue pruning");
    queue.prune(4500);
    require(queue.entries().empty(), "queue pruning runs separately from row publication");
}

struct LayoutSamples {
    const uint64_t* times;
    size_t size;
    size_t consumed = 0;

    static uint64_t read(void* context) noexcept {
        auto& samples = *static_cast<LayoutSamples*>(context);
        const size_t index = samples.consumed++;
        return index < samples.size ? samples.times[index] : 0;
    }
};

void check_independent_layout_samples() {
    HudNoticeQueue queue;
    HudNoticeRows snapshot;
    push(queue, 1000, nullptr, "Oldest");
    push(queue, 1000, nullptr, "Second");
    push(queue, 1000, nullptr, "Newest");
    const auto& entries = queue.entries();
    const auto& oldest = entries[0].state;
    const auto& second = entries[1].state;
    const auto& newest = entries[2].state;
    const std::weak_ptr<const std::string> newest_message = entries[2].message;

    // Newest reaches the removal deadline on its first read. The second entry
    // stays active even when its progress read is already beyond the hold.
    // The oldest entry passes the first check and sees the deadline on read two.
    const uint64_t first_times[]{4500, 3999, 4000, 1250, 6500, 4499, 4500, 4750, 1499};
    LayoutSamples first{first_times, std::size(first_times)};
    snapshot.rebuild(queue, width, height, HudNoticeClock{LayoutSamples::read, &first}, accent);
    const auto& rows = snapshot.rows();
    require(first.consumed == first.size && rows.size() == 2 && entries.size() == 3 &&
                std::string_view(rows[0].message.text) == "Second" &&
                std::string_view(rows[1].message.text) == "Oldest",
            "layout reads newest first and skips the final three reads for a hidden entry");
    require(!newest.expiring && newest.animation_started_ms == 1000 &&
                !second.expiring && second.animation_started_ms == 1000 &&
                oldest.expiring && oldest.animation_started_ms == 4500,
            "the second read sets exit only past the hold endpoint and does not repeat the removal check");
    require(rows[0].background.x == width - (rows[0].background.width + 10.0f) * 0.5f &&
                rows[1].background.x == width - (rows[1].background.width + 10.0f) * 0.5f,
            "the third read advances each animation from its own recorded start");
    require(rows[0].progress.width == rows[0].background.width - 10.0f && rows[1].progress.width == 2.5f,
            "the fourth read may advance an active bar past the hold or roll back a closing bar");

    const uint64_t rollback_times[]{4500, 4500, 4499, 4000, 4499, 1499};
    LayoutSamples rollback{rollback_times, std::size(rollback_times)};
    snapshot.rebuild(queue, width, height, HudNoticeClock{LayoutSamples::read, &rollback}, accent);
    require(rollback.consumed == rollback.size && rows.size() == 1 &&
                oldest.expiring && oldest.animation_started_ms == 4500 &&
                rows[0].background.x == (width - rows[0].background.width) - 10.0f &&
                rows[0].progress.width == rows[0].background.width - 10.0f,
            "rollback retains the stored exit state while the current hold and unsigned animation follow their reads");

    queue.prune(4500);
    require(newest_message.expired(), "a hidden record lends no text ownership to the published rows");
}

void check_public_boundaries() {
    OpenDripHudNotice notice{};
    notice.animation_started_ms = 1000;
    notice.countdown_started_ms = 1000;
    notice.duration_ms = 0;
    notice.glyph = ' ';
    OpenDripHudNoticeRows row{};
    const auto build = [&](uint64_t frame_ms) {
        OpenDripHudNoticesV1 input{sizeof(input), frame_ms, width, height, 10.0f, accent, &notice, 1};
        size_t count = 0;
        require(opendrip_build_hud_notices(&input, &row, 1, &count) == OPENDRIP_OK && count == 1,
                "public notice builder rejected the zero-duration boundary case");
        require(std::isfinite(row.background.x) && std::isfinite(row.background.y) &&
                    std::isfinite(row.background.width) && std::isfinite(row.background.height) &&
                    std::isfinite(row.progress.x) && std::isfinite(row.progress.y) &&
                    std::isfinite(row.progress.width) && std::isfinite(row.progress.height),
                "zero-duration notice produced a non-finite row coordinate");
        require(row.progress.width == 2.5f && row.background.width == 10.0f,
                "zero-duration notice lost its minimum strip width or empty-message width");
    };
    build(1000);  // exact start: not yet expired
    require(!notice.expiring && notice.animation_started_ms == 1000,
            "zero-duration notice changed exit state at its start endpoint");
    build(1001);  // first millisecond past the zero-length countdown
    require(notice.expiring && notice.animation_started_ms == 1001,
            "zero-duration notice did not start exiting after its countdown endpoint");

    notice.animation_started_ms = 1000;
    notice.countdown_started_ms = 1000;
    notice.duration_ms = 100;
    notice.message = "Message";
    notice.message_width = 20.0f;
    notice.expiring = 0;
    const auto width_at = [&](uint64_t frame_ms) {
        OpenDripHudNoticesV1 input{sizeof(input), frame_ms, width, height, 10.0f, accent, &notice, 1};
        size_t count = 0;
        require(opendrip_build_hud_notices(&input, &row, 1, &count) == OPENDRIP_OK && count == 1,
                "public notice builder rejected a countdown edge sample");
        require(std::isfinite(row.progress.x) && std::isfinite(row.progress.width) &&
                    row.background.width == 30.0f,
                "countdown edge produced a non-finite progress strip or lost the message width");
        return row.progress.width;
    };
    require(width_at(1099) == 2.5f,
            "countdown near its end did not clamp to the 2.5-unit progress strip");
}

int trace_message_positions() {
    for (int pixel_width; std::cin >> pixel_width;) {
        uint32_t scale_bits;
        uint64_t elapsed;
        unsigned glyph, batched;
        if (!(std::cin >> scale_bits >> elapsed >> glyph >> batched)) {
            return 1;
        }
        float scale;
        std::memcpy(&scale, &scale_bits, sizeof(scale));
        const float viewport_width = static_cast<float>(pixel_width) / (scale + scale);
        const auto icon = static_cast<uint8_t>(glyph);
        HudNoticeQueue queue;
        HudNoticeRows snapshot;
        push(queue, 1000, nullptr, "Status", icon);
        snapshot.rebuild(queue, viewport_width, height, 1000 + elapsed, accent);
        const auto& row = snapshot.rows().front();
        const float advance = icon == ' ' ? 0.0f :
            opendrip::hud_icon_width(icon, opendrip::notice_glyph_size) + opendrip::notice_glyph_gap;
        const float x = opendrip::hud_notice_message_x(row.background.x, row.message.x, advance, batched != 0);
        const float draw_x = batched ? x * scale : x;
        uint32_t draw_x_bits;
        std::memcpy(&draw_x_bits, &draw_x, sizeof(draw_x_bits));
        std::cout << draw_x_bits << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--message-x") {
        return trace_message_positions();
    }
    try {
        check_cpu_publication();
        check_snapshot_ownership();
        check_nullable_text();
        check_animation();
        check_independent_layout_samples();
        check_public_boundaries();
    } catch (const std::runtime_error& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
