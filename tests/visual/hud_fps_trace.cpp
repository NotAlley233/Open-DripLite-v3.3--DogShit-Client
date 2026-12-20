#include "modules/visual/hud_fps.hpp"
#include "modules/visual/hud_header.hpp"
#include "jvm/frame_stage_clock.hpp"
#include "jvm/performance_counter.hpp"
#include "win_filetime.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <optional>
#include <string>

namespace {

constexpr double zero_seconds() noexcept { return 0; }

uint32_t bits(float value) {
    uint32_t word;
    std::memcpy(&word, &value, sizeof(word));
    return word;
}

uint64_t bits(double value) {
    uint64_t word;
    std::memcpy(&word, &value, sizeof(word));
    return word;
}

float number(uint32_t word) {
    float value;
    std::memcpy(&value, &word, sizeof(value));
    return value;
}

void write_shape(const OpenDripHudRow& shape) {
    std::cout << bits(shape.x) << ' ' << bits(shape.y) << ' '
              << bits(shape.width) << ' ' << bits(shape.height) << ' ' << bits(shape.radius) << ' ';
}

bool reset_stage_timers(opendrip::FrameStageTimers& timers) {
    std::array<int64_t, 6> readings{};
    for (auto& reading : readings) {
        if (!(std::cin >> reading)) {
            return false;
        }
    }
    size_t next = 0;
    bool valid = true;
    const auto read = [&](size_t position) {
        if (next == readings.size() || next % 2 != position) {
            valid = false;
            return int64_t{0};
        }
        return readings[next++];
    };
    timers.reset([&] {
        valid = false;
        return 0.0;
    }, [&] { return read(0); }, [&] { return std::optional{read(1)}; });
    return valid && next == readings.size();
}

bool sample_stage_timers(opendrip::FrameStageTimers& timers) {
    std::array<int64_t, 3> counters{};
    for (auto& counter : counters) {
        if (!(std::cin >> counter)) {
            return false;
        }
    }
    size_t next = 0;
    bool valid = true;
    const auto sampled = timers.sample([&] {
        valid = false;
        return 0.0;
    }, [&]() -> std::optional<int64_t> {
        if (next == counters.size()) {
            valid = false;
            return std::nullopt;
        }
        return counters[next++];
    });
    if (!valid || next != counters.size()) {
        return false;
    }
    const auto write = [](const auto& timing) {
        std::cout << timing.steps << ' ' << bits(timing.elapsed_seconds) << ' ' << timing.due();
    };
    write(sampled.phase6);
    std::cout << ' ';
    write(sampled.phase5);
    std::cout << ' ';
    write(sampled.phase4);
    std::cout << '\n';
    return true;
}

bool check_stage_clock_source() {
    opendrip::FrameStageClock clock{500};
    const auto frequency = [] { return int64_t{1024}; };
    const auto unavailable = [] { return std::optional<int64_t>{}; };
    int fallback_reads = 0;
    double fallback_seconds = 100;
    const auto read_fallback = [&] {
        ++fallback_reads;
        return fallback_seconds;
    };
    clock.reset(read_fallback, frequency, [] { return std::optional<int64_t>{2048}; });
    const auto missed = clock.sample(read_fallback, unavailable);
    const auto recovered = clock.sample(read_fallback, [] { return std::optional<int64_t>{2056}; });
    if (fallback_reads || missed.due() || missed.elapsed_seconds != 0 ||
        recovered.steps != 3 || recovered.elapsed_seconds != 0x1p-7) {
        return false;
    }
    clock.reset(read_fallback, frequency, unavailable);
    fallback_seconds += 0x1p-7;
    const auto fallback = clock.sample(read_fallback, [] { return std::optional<int64_t>{4096}; });
    return fallback_reads == 2 && fallback.steps == 3 && fallback.elapsed_seconds == 0x1p-7;
}

bool check_top_row_publication() {
    constexpr uint32_t blue = 0xff1980cc;
    constexpr uint32_t orange = 0xffcc8019;
    opendrip::HudFps fps;
    fps.reset(0);
    fps.rebuild_row(1000, true);
    opendrip::HudHeader header{true, "OpenDrip", "1.21.4"};
    const auto published = opendrip::layout_hud_top_rows(header, fps.row_label(), false, blue);

    header = {false, "opendrip", nullptr};
    fps.sample(20'000'000);
    if (!published.header.badge || !published.header.title || !published.header.version ||
        std::string_view(published.header.title) != "OpenDrip" ||
        std::string_view(published.header.version) != "1.21.4" || published.accent != blue ||
        published.layout.badge.x != 5.0f || published.fps.mask.x != (published.layout.advance + 5.0f) + 5.0f ||
        published.fps.mask.height != published.layout.title.height || fps.row_label() != "0 FPS") {
        return false;
    }

    const auto next = opendrip::layout_hud_top_rows(header, fps.row_label(), true, orange);
    const auto hidden = opendrip::layout_hud_top_rows({}, {}, true, orange);
    return !next.header.badge && !next.header.version && next.header.title &&
           std::string_view(next.header.title) == "opendrip" &&
           next.accent == orange && next.layout.title.x == 5.0f && next.fps.mask.x == next.layout.advance + 5.0f &&
           next.fps.mask.height == published.fps.mask.height + 5.0f && hidden.fps.mask.width == 0.0f;
}

bool check() {
    constexpr uint64_t filetime_epoch = 116'444'736'000'000'000ULL;
    static_assert(opendrip::unix_filetime_microseconds(filetime_epoch - 1) == 0);
    static_assert(opendrip::unix_filetime_microseconds(filetime_epoch - 10) == -1);
    static_assert(opendrip::unix_filetime_microseconds(filetime_epoch - 9999) / 1000 == 0);
    static_assert(opendrip::unix_filetime_microseconds(filetime_epoch - 10000) / 1000 == -1);
    static_assert(opendrip::unix_filetime_microseconds(filetime_epoch + 10000) / 1000 == 1);
    opendrip::HudFps fps;
    fps.reset(0);
    if (fps.has_sample() || !fps.row_label().empty() || !std::isinf(fps.sample(0))) {
        return false;
    }
    fps.rebuild_row(1, true);
    if (fps.row_label() != "-2147483648 FPS") {
        return false;
    }
    fps.reset(0);
    fps.sample(20'000'000);
    fps.rebuild_row(1000, true);
    if (fps.row_label() != "50 FPS") {
        return false;
    }
    fps.sample(60'000'000);
    fps.sample(140'000'000);
    fps.rebuild_row(1750, false);
    if (!fps.row_label().empty()) {
        return false;
    }
    fps.rebuild_row(1750, true);
    if (fps.row_label() != "50 FPS") {
        return false;
    }
    fps.rebuild_row(1751, true);
    if (fps.row_label() != "21 FPS") {
        return false;
    }
    fps.rebuild_row(2502, true, true);
    if (fps.row_label() != "21 fps") {
        return false;
    }
    const auto model = opendrip::HudFps::row(7, 17, 10, true);
    return check_stage_clock_source() && check_top_row_publication() && model.mask.x == 12 && model.mask.y == 5 &&
           model.mask.width == 30 && model.mask.height == 15 && model.mask.radius == 5 && model.mask.all_corners == 1 &&
           model.mask.ordinary_mask == 0 && model.mask.post_color == 0 &&
           model.text_x == 6.5f && model.text_y == 2.5f;
}

}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--check") {
        return check() ? 0 : 1;
    }
    opendrip::HudFps model;
    opendrip::FrameStageClock phase4_clock{500.0};
    opendrip::FrameStageTimers stage_timers;
    opendrip::FrameElapsedClock stage3_clock;
    for (std::string command; std::cin >> command;) {
        if (command == "row") {
            uint32_t x, w, h;
            bool rounded;
            if (!(std::cin >> x >> w >> h >> rounded)) {
                return 1;
            }
            const auto row = opendrip::HudFps::row(number(x), number(w), number(h), rounded);
            write_shape(row.mask);
            std::cout << bits(row.text_x) << ' ' << bits(row.text_y) << '\n';
        } else if (command == "header") {
            bool rounded, badge, title, detail;
            uint32_t badge_width, title_width, detail_width, title_height, detail_height;
            if (!(std::cin >> rounded >> badge >> title >> detail
                           >> badge_width >> title_width >> detail_width >> title_height >> detail_height)) {
                return 1;
            }
            const opendrip::HudHeaderMetrics metrics{
                badge ? std::optional(number(badge_width)) : std::nullopt,
                title ? std::optional(number(title_width)) : std::nullopt,
                detail ? std::optional(number(detail_width)) : std::nullopt,
                number(title_height), number(detail_height),
            };
            const auto header = opendrip::layout_hud_header(metrics, rounded);
            const auto fps = opendrip::HudFps::row(header.advance, 33, metrics.title_line_height, rounded);
            write_shape(header.badge);
            write_shape(header.title);
            std::cout << bits(header.badge_y) << ' ' << bits(header.title_y) << ' '
                      << bits(header.detail_x) << ' ' << bits(header.detail_y) << ' '
                      << bits(header.advance) << ' ' << bits(fps.mask.x) << '\n';
        } else if (command == "phase4-reset") {
            opendrip::PerformanceCounter counter{};
            if (!(std::cin >> counter.ticks >> counter.frequency)) {
                return 1;
            }
            phase4_clock.reset(zero_seconds, [&] { return counter.frequency; }, [&] { return std::optional{counter.ticks}; });
        } else if (command == "timed-frame") {
            opendrip::PerformanceCounter counter{};
            uint64_t millis;
            bool enabled, show_fps;
            if (!(std::cin >> counter.ticks >> counter.frequency >> millis >> enabled >> show_fps)) {
                return 1;
            }
            const auto timing = phase4_clock.sample(zero_seconds, [&] { return std::optional{counter.ticks}; });
            if (enabled && timing.due()) {
                model.rebuild_row(millis, show_fps);
            }
            std::cout << timing.steps << ' '
                      << (enabled ? static_cast<int64_t>(bits(model.sample(counter.nanoseconds()))) : -1)
                      << ' ' << model.row_label() << '\n';
        } else if (command == "stage-timers-reset") {
            if (!reset_stage_timers(stage_timers)) {
                return 1;
            }
        } else if (command == "stage-timers-sample") {
            if (!sample_stage_timers(stage_timers)) {
                return 1;
            }
        } else if (command == "stage3-reset") {
            int64_t frequency, counter;
            if (!(std::cin >> frequency >> counter)) {
                return 1;
            }
            int reads = 0;
            bool ordered = true;
            stage3_clock.reset([&] {
                ordered = false;
                return 0.0;
            }, [&] {
                ordered &= reads++ == 0;
                return frequency;
            }, [&] {
                ordered &= reads++ == 1;
                return std::optional{counter};
            });
            if (!ordered || reads != 2) {
                return 1;
            }
        } else if (command == "stage3-sample") {
            int64_t counter;
            if (!(std::cin >> counter)) {
                return 1;
            }
            int reads = 0;
            bool fallback_called = false;
            const auto elapsed = stage3_clock.sample([&] {
                fallback_called = true;
                return 0.0;
            }, [&] {
                ++reads;
                return std::optional{counter};
            });
            if (!elapsed || reads != 1 || fallback_called) {
                return 1;
            }
            std::cout << bits(*elapsed) << '\n';
        } else if (command == "frame") {
            uint64_t now, millis;
            bool enabled, phase4, show_fps;
            if (!(std::cin >> now >> millis >> enabled >> phase4 >> show_fps)) {
                return 1;
            }
            if (enabled && phase4) {
                model.rebuild_row(millis, show_fps);
            }
            std::cout << (enabled ? static_cast<int64_t>(bits(model.sample(now))) : -1)
                      << ' ' << model.row_label() << '\n';
        } else {
            uint64_t now;
            if (!(std::cin >> now)) {
                return 1;
            }
            if (command == "reset") {
                model.reset(now);
            } else if (command == "sample") {
                std::cout << bits(model.sample(now)) << '\n';
            } else {
                return 1;
            }
        }
    }
}
