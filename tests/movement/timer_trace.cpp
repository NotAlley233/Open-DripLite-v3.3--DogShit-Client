#include "modules/movement/timer.hpp"

#include <array>
#include <cstring>
#include <iostream>
#include <sstream>

namespace {

using namespace opendrip;

template<class To, class From>
To bit_copy(From value) {
    static_assert(sizeof(To) == sizeof(From));
    To result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

struct Observation {
    bool down = false;
    bool ground = false;
    bool trail = false;
    int32_t hurt = 0;
    float factor = 1.0f;
    std::array<double, 3> velocity{};
    std::ostringstream calls;
};

bool key_down(void* context, int32_t key) {
    auto& observation = *static_cast<Observation*>(context);
    observation.calls << " key " << key;
    return observation.down;
}

double velocity(void* context, Module37Axis axis) {
    auto& observation = *static_cast<Observation*>(context);
    const auto index = static_cast<unsigned>(axis);
    observation.calls << ' ' << "xyz"[index];
    return observation.velocity[index];
}

bool on_ground(void* context) {
    auto& observation = *static_cast<Observation*>(context);
    observation.calls << " ground";
    return observation.ground;
}

int32_t hurt_time(void* context) {
    auto& observation = *static_cast<Observation*>(context);
    observation.calls << " hurt";
    return observation.hurt;
}

bool position_trail_active(void* context) {
    auto& observation = *static_cast<Observation*>(context);
    observation.calls << " trail";
    return observation.trail;
}

float timer_factor(void* context) {
    auto& observation = *static_cast<Observation*>(context);
    observation.calls << " read";
    return observation.factor;
}

void set_timer_factor(void* context, float value) {
    auto& observation = *static_cast<Observation*>(context);
    observation.calls << " write " << bit_copy<uint32_t>(value);
    observation.factor = value;
}

}

int main() {
    using namespace opendrip;
    Module37 module;
    Observation observation;
    const Module37Host host{&observation, key_down, velocity, on_ground, hurt_time,
                            position_trail_active, timer_factor, set_timer_factor};
    bool reset;
    int phase;
    while (std::cin >> reset >> phase) {
        Module37Options options;
        Module37Frame frame;
        uint32_t factor_bits;
        std::array<uint64_t, 3> velocity_bits;
        if (!(std::cin >> options.pause_key >> options.require_movement >> options.require_falling
              >> options.require_hurt >> options.require_position_trail >> factor_bits
              >> options.interval_ticks >> frame.player_available >> frame.world_available
              >> frame.settings_available >> frame.time >> observation.down >> observation.ground
              >> observation.hurt >> observation.trail >> velocity_bits[0] >> velocity_bits[1]
              >> velocity_bits[2])) {
            return 1;
        }
        options.factor = bit_copy<float>(factor_bits);
        for (size_t index = 0; index < velocity_bits.size(); ++index) {
            observation.velocity[index] = bit_copy<double>(velocity_bits[index]);
        }
        if (reset) {
            module = {};
            observation.factor = 1.0f;
        }
        observation.calls.str("");
        if (phase == 3) {
            module.phase_three(options, frame, host);
        } else if (phase == 6) {
            module.phase_six(options, frame, host);
        } else if (phase == 0) {
            module.disable(host);
        } else {
            return 1;
        }
        const auto& state = module.state();
        std::cout << state.last_alternation << ' ' << bit_copy<uint32_t>(state.saved_factor) << ' '
                  << state.alternate_to_normal << ' ' << state.gated << ' '
                  << state.pause_poll_remaining << ' ' << state.paused << ' '
                  << state.hud_color << ' ' << state.hud_accent << ' '
                  << bit_copy<uint64_t>(module.hud_factor(options)) << ' '
                  << bit_copy<uint32_t>(observation.factor) << observation.calls.str() << "\n";
    }
    return std::cin.eof() ? 0 : 1;
}
