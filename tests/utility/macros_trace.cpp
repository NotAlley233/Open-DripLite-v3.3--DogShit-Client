#include "modules/utility/macros.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <sstream>

namespace {

enum Operation { Construct, Key, Phase, Reset, PostRight };

struct Slot {
    int kind;
    int32_t id;
};

struct Observation {
    int32_t revision;
    bool inventory;
    bool window;
    int32_t selected;
    float raw_health;
    std::array<Slot, 9> slots;
    std::ostringstream events;
};

bool inventory_available(void* context) {
    return static_cast<Observation*>(context)->inventory;
}

std::optional<float> health(void* context) {
    const float value = static_cast<Observation*>(context)->raw_health;
    return std::isnan(value) ? 20.0f : std::max(0.0f, value);
}

int32_t find_slot(void* context, int32_t action) {
    auto& observation = *static_cast<Observation*>(context);
    for (size_t index = 0; index < observation.slots.size(); ++index) {
        const Slot& slot = observation.slots[index];
        observation.events << " scan " << index;
        if (slot.kind < 0) {
            continue;
        }
        const bool matches = action == 6
            ? slot.kind == 6
            : opendrip::module26_matches_item(observation.revision, action, slot.id);
        if (matches) {
            return static_cast<int32_t>(index);
        }
    }
    return -1;
}

std::optional<int32_t> selected_slot(void* context) {
    return static_cast<Observation*>(context)->selected;
}

void select_slot(void* context, int32_t slot) {
    static_cast<Observation*>(context)->events << " select " << slot;
}

void schedule_right(void* context, bool pressed, uint64_t delay) {
    static_cast<Observation*>(context)->events << " right " << pressed << ' ' << delay;
}

void schedule_slot(void* context, int32_t slot, uint64_t delay) {
    static_cast<Observation*>(context)->events << " slot " << slot << ' ' << delay;
}

bool post_right(void* context, bool pressed) {
    auto& observation = *static_cast<Observation*>(context);
    if (observation.window) {
        observation.events << " post " << pressed;
    }
    return observation.window;
}

}

int main() {
    using namespace opendrip;
    int32_t revision;
    uint32_t seed;
    if (!(std::cin >> revision >> seed)) {
        return 1;
    }
    Module26 module(seed);
    int operation;
    while (std::cin >> operation) {
        Module26Options options;
        Module26Frame frame;
        frame.version = revision;
        Observation observation{};
        observation.revision = revision;
        int32_t key;
        bool was_down, pressed;
        unsigned int references;
        uint32_t health_bits;
        if (!(std::cin >> key >> was_down >> pressed >> references >> frame.interactable
              >> observation.inventory >> observation.selected >> health_bits
              >> options.health_threshold >> options.repeat_delay >> frame.now >> observation.window)) {
            return 1;
        }
        for (int32_t& action_key : options.action_keys) {
            if (!(std::cin >> action_key)) {
                return 1;
            }
        }
        for (Slot& slot : observation.slots) {
            if (!(std::cin >> slot.kind >> slot.id)) {
                return 1;
            }
        }
        static_assert(sizeof(health_bits) == sizeof(observation.raw_health));
        std::memcpy(&observation.raw_health, &health_bits, sizeof(health_bits));
        frame.player_available = (references & 1) != 0;
        frame.world_available = (references & 2) != 0;
        frame.settings_available = (references & 4) != 0;
        const Module26Host host{
            &observation, inventory_available, health, find_slot, selected_slot,
            select_slot, schedule_right, schedule_slot, post_right,
        };
        switch (operation) {
        case Construct:
            module = Module26(seed);
            break;
        case Key: {
            const bool handled = module.key(options, key, was_down, pressed);
            observation.events << " key " << handled;
            break;
        }
        case Phase:
            module.phase_one(options, frame, host);
            break;
        case Reset:
            module.reset(host);
            break;
        case PostRight:
            module.set_right_held(host, pressed);
            break;
        default:
            return 1;
        }
        const auto& state = module.state();
        std::cout << state.action << ' ' << state.last_slot << ' ' << state.saved_slot << ' '
                  << state.cooldown_until << ' ' << state.switched_for_health << ' '
                  << state.field_a9c << ' ' << state.field_aa0 << ' ' << state.right_held
                  << observation.events.str() << " end\n";
    }
    return std::cin.eof() ? 0 : 1;
}
