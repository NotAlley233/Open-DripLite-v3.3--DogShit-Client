#include "modules/combat/hit_select.hpp"

#include <iostream>
#include <string>

namespace {

using namespace opendrip;

struct Frame {
    Module44Crosshair crosshair;
    std::string actions;

    Module44Host host() noexcept {
        return {
            this,
            [](void* context) {
                auto& frame = *static_cast<Frame*>(context);
                frame.actions += 'C';
                return frame.crosshair;
            },
            [](void* context) { static_cast<Frame*>(context)->actions += 'S'; },
        };
    }
};

void print(const Module44State& state, const std::string& result) {
    std::cout << state.blocked << ' ' << state.release_consumed << ' ' << state.zero_hurt_frames << ' '
              << state.zero_hurt_match << ' ' << state.saw_unblocked_event << ' ' << state.event_frames << ' '
              << state.local_hurt_latched << ' ' << state.swing_requested << ' ' << state.tracked_id << ' '
              << state.tracked_hurt << ' ' << state.hit_count << ' ' << (result.empty() ? "-" : result) << '\n';
}

}

int main() {
    Module44 module;
    for (std::string command; std::cin >> command;) {
        if (command == "reset") {
            module = Module44{};
        } else if (command == "step") {
            Frame fixture;
            Module44Frame frame;
            Module44Options options;
            Module44Target nearest{};
            int valid = 0, has_nearest = 0, relation = 0, animate = 0;
            int32_t override_hurt = 0;
            if (!(std::cin >> valid >> frame.local_hurt_time >> frame.local_age >> frame.last_attack_age >> has_nearest >>
                  nearest.id >> nearest.hurt_time >> relation >> override_hurt >> options.hurt_threshold >> animate)) {
                return 1;
            }
            frame.interactable = valid != 0;
            if (has_nearest) {
                frame.nearest = nearest;
            }
            fixture.crosshair.matches_nearest = relation == 1;
            if (relation == 2) {
                fixture.crosshair.hurt_override = override_hurt;
            }
            options.animate_swing = animate != 0;
            module.phase_one(options, frame, fixture.host());
            print(module.state(), fixture.actions);
        } else if (command == "key") {
            int32_t key = 0;
            int pressed = 0;
            if (!(std::cin >> key >> pressed)) {
                return 1;
            }
            const bool handled = module.key(key, pressed != 0);
            print(module.state(), handled ? "1" : "0");
        } else if (command == "deactivate") {
            module.deactivate();
            print(module.state(), "-");
        } else {
            return 1;
        }
    }
}
