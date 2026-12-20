#include "modules/combat/velocity.hpp"

#include <cstring>
#include <iostream>
#include <sstream>

namespace {

template <typename Bits, typename Float>
Bits bits(Float value) {
    static_assert(sizeof(Bits) == sizeof(Float));
    Bits result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

struct Observation {
    int32_t jump_key;
    std::ostringstream actions;
};

void jump(void* context, bool pressed) {
    auto& observation = *static_cast<Observation*>(context);
    if (observation.jump_key == 57) {
        observation.actions << " jump " << pressed;
    }
}

void write_velocity(void* context, double x, double z) {
    auto& observation = *static_cast<Observation*>(context);
    observation.actions << " write " << bits<uint64_t>(x) << ' ' << bits<uint64_t>(z);
}

}

int main() {
    using namespace opendrip;
    int32_t revision;
    uint32_t seed;
    if (!(std::cin >> revision >> seed)) {
        return 1;
    }
    Module38 module(seed);
    bool reset;
    while (std::cin >> reset) {
        Module38Options options;
        Module38Frame frame;
        Observation observation{};
        int references;
        size_t count;
        uint64_t last_secondary_attack;
        bool secondary_enabled;
        if (!(std::cin >> frame.millis >> last_secondary_attack >> references >> frame.input_available
              >> frame.left_down >> secondary_enabled >> options.mode >> options.require_nearby
              >> options.require_attack >> options.require_sprinting >> options.check_target_hurt
              >> options.chance >> options.horizontal_min >> options.horizontal_max >> options.away_min
              >> options.away_max >> options.hurt_offset >> frame.hurt_time >> frame.sprinting
              >> frame.on_ground >> frame.age >> frame.last_attack_age >> frame.yaw
              >> frame.velocity[0] >> frame.velocity[1] >> frame.velocity[2]
              >> observation.jump_key >> count)) {
            return 1;
        }
        if (secondary_enabled) {
            frame.last_secondary_attack_millis = last_secondary_attack;
        }
        frame.version = revision;
        frame.player_available = (references & 1) != 0;
        frame.world_available = (references & 2) != 0;
        frame.settings_available = (references & 4) != 0;
        for (size_t index = 0; index < count; ++index) {
            Module38Candidate candidate;
            if (!(std::cin >> candidate.position[0] >> candidate.position[1] >> candidate.position[2]
                  >> candidate.local_player >> candidate.id >> candidate.hurt_time >> candidate.health
                  >> candidate.dead)) {
                return 1;
            }
            frame.players.push_back(candidate);
        }
        if (reset) {
            module = Module38(seed);
        }
        module.phase_one(options, frame, {&observation, jump, write_velocity});
        const auto& state = module.state();
        std::cout << state.hurt_latched << ' ' << state.jump_pending << ' ' << state.attack_gap << ' '
                  << state.target_hurt_increases << ' ' << state.target_hurt_time << ' ' << state.target_id << ' '
                  << bits<uint32_t>(options.away_min) << ' ' << bits<uint32_t>(options.away_max)
                  << observation.actions.str() << " end\n";
    }
    return std::cin.eof() ? 0 : 1;
}
