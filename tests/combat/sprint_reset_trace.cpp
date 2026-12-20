#include "modules/combat/sprint_reset.hpp"
#include "modules/movement/sprint.hpp"

#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace opendrip;

struct Frame {
    int sprinting = 0, forward_state = 0, weapon = 0, has_target = 0;
    Module1Hit hit{};
    uint64_t before = 0, after = 0;
    int restore_forward = 0, sprint_down = 0;
    bool second_clock = false;
    std::vector<std::string> actions;

    Module1Host host(bool interactable) {
        return {
            this, interactable,
            [](void* context) { return static_cast<Frame*>(context)->sprinting != 0; },
            [](void* context) { return static_cast<int16_t>(static_cast<Frame*>(context)->forward_state); },
            [](void* context) { return static_cast<Frame*>(context)->weapon != 0; },
            [](void* context) -> std::optional<Module1Hit> {
                const auto& frame = *static_cast<Frame*>(context);
                return frame.has_target ? std::optional(frame.hit) : std::nullopt;
            },
            [](void* context) {
                auto& frame = *static_cast<Frame*>(context);
                const auto value = frame.second_clock ? frame.after : frame.before;
                frame.second_clock = true;
                return value;
            },
            [](void* context, Module39Binding binding, bool pressed) {
                static_cast<Frame*>(context)->actions.push_back(
                    std::to_string(static_cast<int>(binding)) + (pressed ? "=1" : "=0"));
            },
            [](void* context) { return static_cast<Frame*>(context)->restore_forward != 0; },
            [](void* context) { return static_cast<Frame*>(context)->sprint_down != 0; },
            [](void* context) { static_cast<Frame*>(context)->actions.emplace_back("collision=1"); },
        };
    }
};

}

int main() {
    Module1 module;
    Module35 sprint;
    for (std::string command; std::cin >> command;) {
        Frame frame;
        if (command == "reset") {
            uint32_t seed = 0;
            if (!(std::cin >> seed)) {
                return 1;
            }
            module = Module1(seed);
            sprint = Module35();
            continue;
        }
        if (command == "step") {
            Module1Options options;
            int require_weapon = 0, interactable = 0;
            if (!(std::cin >> options.mode >> options.delay_millis >> options.duration_millis >> require_weapon >>
                  interactable >> frame.sprinting >> frame.forward_state >> frame.weapon >> frame.has_target >>
                  frame.hit.age >> frame.hit.last_attack_age >> frame.hit.target_hurt_time >> frame.before >>
                  frame.after >> frame.restore_forward >> frame.sprint_down)) {
                return 1;
            }
            options.require_held_weapon = require_weapon != 0;
            module.phase_one(options, frame.host(interactable != 0), sprint);
        } else if (command != "deactivate") {
            return 1;
        }
        std::cout << sprint.blocked_ticks() << ' ';
        if (frame.actions.empty()) {
            std::cout << '-';
        } else {
            for (std::size_t i = 0; i < frame.actions.size(); ++i) {
                std::cout << (i ? "," : "") << frame.actions[i];
            }
        }
        std::cout << '\n';
    }
}
