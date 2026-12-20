#include "modules/visual/notifications.hpp"

#include <iomanip>
#include <iostream>

int main() {
    opendrip::HudNoticeQueue queue;
    std::string action;
    uint64_t now;
    while (std::cin >> action >> now) {
        if (action == "push") {
            bool titled, lowercase;
            unsigned glyph;
            uint32_t kind;
            std::string title, message;
            if (!(std::cin >> titled >> lowercase >> glyph >> kind >>
                  std::quoted(title) >> std::quoted(message))) {
                return 1;
            }
            const OpenDripHudNoticeEventV1 event{sizeof(event), titled ? title.c_str() : nullptr,
                                                message.c_str(), kind, static_cast<uint8_t>(glyph), lowercase};
            queue.push(event, now);
        } else if (action == "roster") {
            bool added, lowercase;
            std::string name;
            if (!(std::cin >> added >> lowercase >> std::quoted(name))) {
                return 1;
            }
            queue.push_roster_change(name, added, lowercase, now);
        } else if (action == "status") {
            uint32_t value, absent, empty;
            if (!(std::cin >> value >> absent >> empty)) {
                return 1;
            }
            const std::array<std::string, 4> texts{"Initial", "Red", "Yellow", "Accent"};
            const auto message = [&](size_t index) -> const char* {
                const uint32_t bit = 1U << index;
                if (absent & bit) {
                    return nullptr;
                }
                return empty & bit ? "" : texts[index].c_str();
            };
            const OpenDripHudStatusV1 status{sizeof(status), value, message(0), message(1), message(2), message(3)};
            queue.set_status(&status);
        } else if (action == "status-off") {
            queue.set_status(nullptr);
        } else if (action == "reset") {
            queue = {};
        } else if (action == "collect") {
            bool enabled, lowercase;
            std::string name;
            if (!(std::cin >> enabled >> lowercase >> std::quoted(name))) {
                return 1;
            }
            queue.collect_module_change(name.c_str(), enabled, lowercase);
        } else if (action == "flush") {
            bool lowercase;
            if (!(std::cin >> lowercase)) {
                return 1;
            }
            queue.flush_pending(now, lowercase);
        } else if (action == "prune") {
            queue.prune(now);
        } else if (action == "flush-timed" || action == "prune-timed") {
            struct Samples {
                std::vector<uint64_t> readings;
                size_t next = 0;
            } samples{std::vector<uint64_t>(static_cast<size_t>(now))};
            for (auto& reading : samples.readings) {
                if (!(std::cin >> reading)) {
                    return 1;
                }
            }
            const opendrip::HudNoticeClock clock{[](void* context) noexcept {
                auto& script = *static_cast<Samples*>(context);
                const auto index = script.next++;
                return index < script.readings.size() ? script.readings[index] : 0;
            }, &samples};
            if (action == "flush-timed") {
                queue.flush_pending(clock, false);
            } else {
                queue.prune(clock);
            }
            if (samples.next != samples.readings.size()) {
                return 1;
            }
        } else {
            return 1;
        }

        std::cout << queue.entries().size() << '\n';
        for (const auto& entry : queue.entries()) {
            const auto& state = entry.state;
            std::cout << state.animation_started_ms << ' ' << state.countdown_started_ms << ' ' <<
                         state.duration_ms << ' ' << state.kind << ' ' << static_cast<unsigned>(state.glyph) << ' ' <<
                         static_cast<unsigned>(state.expiring) << ' ' << static_cast<bool>(entry.title) << ' ' <<
                         static_cast<bool>(entry.message) << ' ' <<
                         std::quoted(entry.title ? *entry.title : std::string{}) << ' ' <<
                         std::quoted(entry.message ? *entry.message : std::string{}) << '\n';
        }
    }
    return std::cin.eof() ? 0 : 1;
}
