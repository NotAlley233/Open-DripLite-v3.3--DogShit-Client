#include "modules/combat/backtrack.hpp"

#include <cstring>
#include <iostream>

namespace {

uint64_t bits(double value) {
    uint64_t result;
    std::memcpy(&result, &value, sizeof result);
    return result;
}

void print(const opendrip::NativeReadGateSnapshot& state, bool query) {
    std::cout << state.active << ' ' << state.tracked_id << ' ' << state.start_millis << ' '
              << state.inactive_updates << ' ' << query;
    for (const auto axis : state.target_position) {
        std::cout << ' ' << bits(axis);
    }
    for (const auto axis : state.previous_local_position) {
        std::cout << ' ' << bits(axis);
    }
    std::cout << '\n';
}

bool stage(opendrip::NativeReadGate& gate) {
    using namespace opendrip;
    NativeReadGatePolicy policy;
    NativeReadGateFrame frame;
    int phase, available;
    std::size_t candidates;
    if (!(std::cin >> phase >> frame.frame_millis >> policy.hold_millis >> frame.ready >> available >>
          policy.require_weapon >> frame.holds_weapon >> frame.attack_button_down >>
          policy.count_secondary_activity >> frame.secondary_activity_millis >> policy.require_recent_attack >>
          policy.minimum_distance >> policy.maximum_distance >> frame.local_yaw >> frame.local_position[0] >>
          frame.local_position[1] >> frame.local_position[2] >> candidates)) {
        return false;
    }
    frame.ready = frame.ready && available == 7;
    frame.candidates.resize(candidates);
    for (auto& candidate : frame.candidates) {
        bool eligible;
        if (!(std::cin >> candidate.id >> candidate.position[0] >> candidate.position[1] >> candidate.position[2] >>
              candidate.hurt_time >> eligible)) {
            return false;
        }
        candidate.health = 20.0f;
        candidate.dead = !eligible;
    }
    if (phase == 2) {
        gate.stage2(policy, frame);
    } else if (phase == 3) {
        gate.stage3(policy, frame.frame_millis);
    }
    return true;
}

}

int main() {
    opendrip::NativeReadGate gate;
    char operation;
    while (std::cin >> operation) {
        bool result = false;
        switch (operation) {
        case 'n':
        case 'r':
            gate.reset();
            break;
        case 'p':
            if (!stage(gate)) {
                return 1;
            }
            break;
        case 'q': {
            bool allowed;
            if (!(std::cin >> allowed)) {
                return 1;
            }
            result = gate.query(allowed);
            break;
        }
        default:
            return 1;
        }
        print(gate.snapshot(), result);
    }
    return std::cin.eof() ? 0 : 1;
}
