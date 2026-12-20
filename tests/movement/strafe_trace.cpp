#include "modules/movement/strafe.hpp"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace opendrip;

std::string bits(float value) {
    uint32_t raw = 0;
    std::memcpy(&raw, &value, sizeof(value));
    return std::to_string(raw);
}

struct Frame {
    uint64_t before = 0, after = 0;
    bool second_clock = false;
    int eligible = 0, mask = 1;
    Module36Hit hit{};
    std::vector<std::string> events;

    Module36Host host(bool interactable, bool live_frame) {
        return {
            this, interactable, live_frame,
            [](void* context) {
                auto& frame = *static_cast<Frame*>(context);
                const auto current = frame.second_clock ? frame.after : frame.before;
                frame.second_clock = true;
                return current;
            },
            [](void* context, float bearing, float range) {
                static_cast<Frame*>(context)->events.push_back("s=" + bits(bearing) + "/" + bits(range));
            },
            [](void* context, const Module36Options&) {
                auto& frame = *static_cast<Frame*>(context);
                frame.events.emplace_back("e");
                return frame.eligible != 0;
            },
            [](void* context) -> std::optional<Module36Hit> {
                auto& frame = *static_cast<Frame*>(context);
                frame.events.emplace_back("h");
                return frame.hit;
            },
            [](void* context, float range) {
                auto& frame = *static_cast<Frame*>(context);
                frame.events.push_back("m=" + bits(range));
                return frame.mask;
            },
            [](void* context, Module39Binding slot, bool pressed, bool suppress) {
                static_cast<Frame*>(context)->events.push_back("k=" + std::to_string(static_cast<int32_t>(slot)) +
                    "/" + std::to_string(pressed) + "/" + std::to_string(suppress));
            },
            [](void* context, Module39Binding slot) {
                static_cast<Frame*>(context)->events.push_back("r=" + std::to_string(static_cast<int32_t>(slot)));
            },
        };
    }
};

}

int main() {
    Module36 module;
    for (std::string command; std::cin >> command;) {
        Frame frame;
        int interactable = 0;
        if (command == "reset") {
            uint32_t seed = 0;
            if (!(std::cin >> seed)) {
                return 1;
            }
            module = Module36(seed);
            continue;
        }
        if (command == "step" || command == "step_hit") {
            Module36Options options;
            int live_frame = 0;
            if (!(std::cin >> interactable >> live_frame >> options.range >> options.interval_ticks >>
                  frame.before >> frame.after >> frame.eligible >> frame.mask)) {
                return 1;
            }
            options.require_recent_hit = command == "step_hit";
            if (options.require_recent_hit) {
                int present = 0;
                Module36TargetHit target{};
                if (!(std::cin >> frame.hit.local_hurt_time >> frame.hit.local_age >> frame.hit.last_attack_age >>
                      present >> target.id >> target.hurt_time)) {
                    return 1;
                }
                if (present) {
                    frame.hit.target = target;
                }
            }
            module.phase_one(options, frame.host(interactable != 0, live_frame != 0));
        } else if (command == "deactivate" && (std::cin >> interactable)) {
            module.deactivate(frame.host(interactable != 0, false));
        } else {
            return 1;
        }
        const auto timing = module.timing();
        std::cout << timing.delay << ' ' << timing.start << ' ';
        if (frame.events.empty()) {
            std::cout << '-';
        } else {
            for (std::size_t i = 0; i < frame.events.size(); ++i) {
                std::cout << (i ? "," : "") << frame.events[i];
            }
        }
        std::cout << '\n';
    }
}
