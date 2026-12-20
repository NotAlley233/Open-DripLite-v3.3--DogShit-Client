#include "modules/utility/right_clicker.hpp"
#include "modules/combat/auto_clicker_sampling.hpp"

#include <cstring>
#include <iostream>
#include <string>

namespace {

using namespace opendrip;

struct Host {
    uint64_t ticks = 0;
    uint64_t stride = 0;
    bool window = true;
    bool right = false;
    bool reject_holds = false;
    size_t hold_draws = 0;
    std::string calls;

    Module34Sources sources() {
        return {this,
                [](void* context) {
                    auto& host = *static_cast<Host*>(context);
                    host.calls += 'T';
                    const double seconds = static_cast<double>(host.ticks) / 1000.0;
                    host.ticks += host.stride;
                    return static_cast<uint64_t>(seconds * 1000.0);
                },
                [](void* context) {
                    static_cast<Host*>(context)->calls += 'U';
                    return 0.6;
                },
                [](void* context, bool pressed) {
                    static_cast<Host*>(context)->calls += pressed ? 'P' : 'M';
                    return pressed ? 0.25 : 0.75;
                },
                [](void* context) {
                    auto& host = *static_cast<Host*>(context);
                    host.calls += 'F';
                    const auto draw = host.hold_draws++;
                    return host.reject_holds ? (draw == 0 ? 0.75 : 0.625) : (draw % 2 == 0 ? 0.2 : 0.8);
                },
                [](void* context, bool pressed) {
                    auto& host = *static_cast<Host*>(context);
                    if (host.window) {
                        host.calls += pressed ? 'R' : 'r';
                    }
                }};
    }
};

template <class Result, class Value>
Result bits(Value value) {
    static_assert(sizeof(Result) == sizeof(Value));
    Result result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

bool bit(unsigned value, unsigned index) {
    return ((value >> index) & 1) != 0;
}

}

int main() {
    Module34 module;
    Module7Sampling sampling;
    Host host;
    std::string command;
    while (std::cin >> command) {
        host.calls.clear();
        if (command == "reset") {
            module = {};
            host = {};
            continue;
        }
        if (command == "seed") {
            Module7SamplingSeeds seeds;
            for (const size_t index : {size_t{0}, size_t{2}}) {
                auto& bank = seeds.rates[index];
                if (!(std::cin >> bank.draw >> bank.steps >> bank.height >> bank.slope >> bank.pivot >> bank.refresh)) {
                    return 1;
                }
            }
            if (!(std::cin >> seeds.hold_fraction >> seeds.unit)) {
                return 1;
            }
            sampling.seed(seeds);
            continue;
        }
        if (command == "draw") {
            char stream = 0;
            uint64_t wall_millis = 0;
            if (!(std::cin >> stream >> wall_millis)) {
                return 1;
            }
            const auto value = stream == 'U' ? sampling.unit() : stream == 'F' ? sampling.hold_fraction()
                : sampling.rate_mix(Module7Button::left, stream == 'P', wall_millis);
            std::cout << bits<uint64_t>(value) << '\n';
            continue;
        }
        if (command == "stop") {
            module.deactivate(host.right, host.sources());
        } else if (command == "step") {
            unsigned flags = 0, config = 0;
            unsigned item = 0;
            Module34Options options;
            int32_t use_ticks = 0;
            if (!(std::cin >> host.ticks >> host.stride >> flags >> config >> item >> use_ticks >>
                  options.startup_delay_ms >> options.rate)) {
                return 1;
            }
            options.blocks_only = bit(config, 0);
            options.wool_only = bit(config, 1);
            options.throwables_only = bit(config, 2);
            options.shift_inventory = bit(config, 3);
            options.pause_while_left = bit(config, 4);
            host.right = bit(flags, 6);
            host.window = bit(flags, 9);
            host.reject_holds = bit(flags, 11);
            host.hold_draws = 0;
            const Module34Frame frame{bit(flags, 0), bit(flags, 1), bit(flags, 2), bit(flags, 3), bit(flags, 4),
                                      bit(flags, 5), bit(flags, 7), host.right, bit(flags, 8), item != 0,
                                      item == 1 || item == 2, item == 4 || item == 5, bit(flags, 10), use_ticks};
            module.phase_five(options, frame, host.sources());
        } else {
            return 1;
        }
        const auto& state = module.state();
        std::cout << state.physical_down << ' ' << state.effective_down << ' ' << state.restored << ' '
                  << state.interactable << ' ' << state.waiting_for_start << ' ' << state.delay << ' '
                  << state.start << ' ' << bits<uint32_t>(state.hold_fraction) << ' ' << bits<uint32_t>(state.rate)
                  << ' ' << (host.calls.empty() ? "-" : host.calls) << '\n';
    }
}
