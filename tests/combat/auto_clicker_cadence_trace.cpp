#include "modules/combat/auto_clicker_cadence.hpp"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace opendrip;

struct Draws {
    std::vector<double> values;
    std::string calls;
    size_t draw_index = 0;
    uint64_t millis = 0;

    double take(char call) {
        calls += call;
        return values.at(draw_index++);
    }

    Module7CadenceSources sources() {
        return {
            this,
            [](void* context) { return static_cast<Draws*>(context)->take('U'); },
            [](void* context, Module7Button button, bool pressed) {
                const int channel = static_cast<int>(button) + (pressed ? 2 : 0);
                return static_cast<Draws*>(context)->take(static_cast<char>('0' + channel));
            },
            [](void* context) { return static_cast<Draws*>(context)->take('F'); },
            [](void* context) {
                auto& draws = *static_cast<Draws*>(context);
                draws.calls += 'T';
                return draws.millis;
            },
        };
    }
};

uint32_t bits(float value) {
    uint32_t result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

}

int main() {
    int channel = 0;
    while (std::cin >> channel) {
        bool pressed = false;
        float rate = 0;
        Module7Cadence state;
        Module7CadenceOptions options;
        Module7CadenceInputs inputs;
        Draws draws;
        auto& interval = state.intervals.at(static_cast<size_t>(channel));
        size_t draw_count = 0;
        if (!(std::cin >> pressed >> rate >> options.mode >> options.short_release >> inputs.container_open >>
                inputs.nearby >> inputs.target_hurt >> inputs.attack_delay_gate >> interval.rate >>
                interval.hold_fraction >> state.remaining >> state.restart_chance[0] >> state.restart_chance[1] >>
                state.slow_run >> state.last_run_nearby >> state.short_release_phase >> draws.millis >> draw_count)) {
            return 1;
        }
        draws.values.resize(draw_count);
        for (auto& value : draws.values) {
            if (!(std::cin >> value)) {
                return 1;
            }
        }
        state.reschedule(static_cast<Module7Button>(channel), pressed, rate, options, inputs, draws.sources());
        std::cout << interval.start << ' ' << interval.delay << ' ' << bits(interval.rate) << ' '
                  << bits(interval.hold_fraction) << ' ' << state.remaining << ' ' << bits(state.restart_chance[0]) << ' '
                  << bits(state.restart_chance[1]) << ' ' << state.slow_run << ' ' << state.last_run_nearby << ' '
                  << state.short_release_phase << ' ' << draws.calls << '\n';
    }
}
