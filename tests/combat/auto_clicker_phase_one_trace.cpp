#include "modules/combat/auto_clicker_phase_one.hpp"

#include <cstring>
#include <iostream>
#include <string>

namespace {

using namespace opendrip;

void print(const Module7PhaseOneState& state) {
    std::cout << static_cast<uint32_t>(state.hurt_cycle) << ' ' << state.latched_attack_age << ' '
              << state.fall_latched << ' ' << state.waiting_for_fall << ' ' << state.attack_delay_gate << '\n';
}

}

int main() {
    Module7PhaseOne phase;
    for (std::string command; std::cin >> command;) {
        if (command == "reset") {
            phase = Module7PhaseOne{};
        } else if (command == "step") {
            Module7PhaseOneFrame frame;
            int32_t nearest_hurt_time = 0;
            bool has_nearest = false;
            uint32_t vertical_velocity_bits = 0;
            if (!(std::cin >> frame.interactable >> frame.has_local_player >> frame.has_world >> frame.has_settings >>
                  frame.local_hurt_time >> frame.local_age >> frame.last_attack_age >> vertical_velocity_bits >>
                  has_nearest >> nearest_hurt_time)) {
                return 1;
            }
            std::memcpy(&frame.vertical_velocity, &vertical_velocity_bits, sizeof(vertical_velocity_bits));
            if (has_nearest) {
                frame.nearest_hurt_time = nearest_hurt_time;
            }
            phase.update(frame);
        } else if (command == "deactivate") {
            phase.deactivate();
        } else if (command == "clear_cycle_flags") {
            phase.clear_hurt_cycle_flags();
        } else if (command == "clear_fall_wait") {
            phase.clear_waiting_for_fall();
        } else {
            return 1;
        }
        print(phase.state());
    }
}
