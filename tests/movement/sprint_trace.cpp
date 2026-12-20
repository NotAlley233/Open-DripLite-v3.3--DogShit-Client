#include "modules/movement/sprint.hpp"

#include <cstdint>
#include <iostream>
#include <sstream>

namespace {

constexpr int cold = 0xff;
constexpr int unchanged = -1;

struct Observation {
    const opendrip::Module35& module;
    bool host_sprinting = false;
    int binding_cache = 0;
    int sprint_cache = 0;
    std::ostringstream actions;
};

void set_binding(void* context, bool pressed) {
    auto& observation = *static_cast<Observation*>(context);
    observation.actions << " bind " << pressed << ' ' << observation.module.blocked_ticks();
    observation.binding_cache = pressed;
}

bool read_sprinting(void* context) {
    auto& observation = *static_cast<Observation*>(context);
    if (observation.sprint_cache == cold) {
        observation.actions << " read " << observation.host_sprinting;
        observation.sprint_cache = observation.host_sprinting;
    }
    return observation.sprint_cache != 0;
}

void set_sprinting(void* context, bool sprinting) {
    auto& observation = *static_cast<Observation*>(context);
    observation.actions << " sprint " << sprinting;
    observation.sprint_cache = sprinting;
}

}

int main() {
    using namespace opendrip;
    Module35 module;
    Observation observation{module, false, 0, 0, {}};
    const Module35Host host{&observation, set_binding, read_sprinting, set_sprinting};
    char operation;
    while (std::cin >> operation) {
        bool interactable;
        int binding_cache;
        int sprint_cache;
        int32_t initial_ticks;
        if (!(std::cin >> interactable >> observation.host_sprinting
              >> binding_cache >> sprint_cache >> initial_ticks)) {
            return 1;
        }
        if (binding_cache != unchanged) {
            observation.binding_cache = binding_cache;
        }
        if (sprint_cache != unchanged) {
            observation.sprint_cache = sprint_cache;
        }
        observation.actions.str({});
        switch (operation) {
        case 'n':
            module = Module35(initial_ticks);
            break;
        case 'p':
            module.phase_one(interactable, host);
            break;
        case 'd':
            module.deactivate(host);
            break;
        case 'a':
            module.pause_for_secondary_attack(host);
            break;
        default:
            return 1;
        }
        std::cout << module.blocked_ticks() << ' ' << observation.binding_cache << ' '
                  << observation.sprint_cache << observation.actions.str() << " end\n";
    }
    return std::cin.eof() ? 0 : 1;
}
