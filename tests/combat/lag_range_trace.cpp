#include "../../src/modules/combat/lag_range.hpp"

#include <cstring>
#include <iostream>

namespace {

std::uint32_t float_bits(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

}

int main() {
    opendrip::WriteDelayState model;
    unsigned draws = 0;
    unsigned clock_reads = 0;
    char action;
    while (std::cin >> action) {
        int choice = 0;
        std::int32_t milliseconds = -123456;
        if (action == 's') {
            opendrip::WriteDelayFrame frame;
            bool require_weapon, has_target;
            std::int32_t target_hurt;
            double near_sample, far_sample;
            std::size_t count;
            if (!(std::cin >> frame.ready >> require_weapon >> frame.holds_weapon >> frame.player_age
                           >> frame.last_attack_age >> frame.player_hurt_time >> has_target >> target_hurt
                           >> frame.timestamp_millis >> near_sample >> far_sample >> count)) {
                return 1;
            }
            if (has_target) {
                frame.attack_target_hurt_time = target_hurt;
            }
            frame.candidates.resize(count);
            for (auto& candidate : frame.candidates) {
                if (!(std::cin >> candidate.entity_id >> candidate.eligible
                               >> candidate.position[0] >> candidate.position[1] >> candidate.position[2])) {
                    return 1;
                }
            }
            unsigned stage_draws = 0;
            model.stage2(frame, require_weapon, [&] {
                ++draws;
                return stage_draws++ % 2 == 0 ? near_sample : far_sample;
            });
        } else if (action == 'q') {
            bool allowed;
            std::int32_t configured;
            std::int64_t time;
            if (!(std::cin >> allowed >> configured >> time)) {
                return 1;
            }
            choice = static_cast<int>(model.query_delay(allowed, configured, milliseconds, [&] {
                ++clock_reads;
                return time;
            }));
        } else if (action == 'r') {
            model.reset();
        } else if (action == 'n') {
            model = {};
            draws = 0;
            clock_reads = 0;
        } else {
            return 1;
        }
        const auto& state = model.snapshot();
        std::cout << static_cast<int>(state.mode) << ' ' << state.started_millis << ' '
                  << state.stage_countdown << ' ' << state.weapon_latched << ' ' << state.release_countdown << ' '
                  << state.attack_latched << ' ' << state.previous_target_hurt_time << ' ' << state.target_entity_id
                  << ' ' << float_bits(state.near_distance) << ' ' << float_bits(state.far_distance) << ' '
                  << state.primary_color << ' ' << state.secondary_color << ' ' << draws << ' ' << clock_reads << ' '
                  << choice << ' ' << milliseconds << '\n';
    }
}
