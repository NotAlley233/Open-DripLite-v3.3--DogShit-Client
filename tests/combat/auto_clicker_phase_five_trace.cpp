#include "modules/combat/auto_clicker.hpp"

#include <cstring>
#include <iostream>
#include <string>

namespace {

using namespace opendrip;

struct Host {
    Module7HeldItem item = Module7HeldItem::empty;
    int32_t use_ticks = 0;
    bool mining = false;
    bool block_hit = false;
    bool window = false;
    int32_t filter = -1;
    std::optional<Module7Target> target;
    std::optional<int32_t> slot;
    uint64_t now = 0;
    bool high_fraction = false;
    std::string calls;

    Module7Host callbacks() {
        return {
            this,
            [](void* self) { return static_cast<Host*>(self)->item; },
            [](void* self) { return static_cast<Host*>(self)->use_ticks; },
            [](void* self) { return static_cast<Host*>(self)->mining; },
            [](void* self) { return static_cast<Host*>(self)->block_hit; },
            [](void* self) { return static_cast<Host*>(self)->target; },
            [](void* self) { return static_cast<Host*>(self)->slot; },
            [](void* self) { return static_cast<Host*>(self)->filter; },
            [](void* self, Module7Button button, bool pressed) {
                auto& host = *static_cast<Host*>(self);
                if (host.window) {
                    host.calls += button == Module7Button::left ? (pressed ? 'L' : 'l') : (pressed ? 'R' : 'r');
                }
            },
        };
    }

    Module7Sources sources() {
        return {{
            this,
            [](void* self) {
                static_cast<Host*>(self)->calls += 'U';
                return 0.6;
            },
            [](void* self, Module7Button button, bool pressed) {
                static_cast<Host*>(self)->calls += static_cast<char>('0' + static_cast<int>(button) + (pressed ? 2 : 0));
                return 0.4;
            },
            [](void* self) {
                auto& host = *static_cast<Host*>(self);
                host.calls += 'F';
                host.high_fraction = !host.high_fraction;
                return host.high_fraction ? 0.2 : 0.8;
            },
            [](void* self) {
                auto& host = *static_cast<Host*>(self);
                host.calls += 'T';
                return host.now;
            },
        }};
    }
};

uint32_t bits(float value) {
    uint32_t result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

void print(const Module7& module, const Host& host) {
    const auto& state = module.state();
    const auto& cadence = module.cadence();
    const auto& phase_one = module.phase_one_state();
    std::cout << state.left.effective_down << ' ' << state.right.effective_down << ' '
              << state.left.physical_down << ' ' << state.right.physical_down << ' '
              << state.left.restored << ' ' << state.right.restored << ' ' << state.initialized << ' '
              << state.container_open << ' ' << state.interactable << ' ' << state.mining << ' '
              << state.nearby << ' ' << state.target_hurt << ' ' << state.container_slot << ' '
              << state.right_target_id << ' ' << state.right_target_threshold << ' ' << state.right_target_hurt_time;
    for (const auto& interval : cadence.intervals) {
        std::cout << ' ' << interval.delay << ' ' << interval.start << ' ' << bits(interval.rate)
                  << ' ' << bits(interval.hold_fraction);
    }
    std::cout << ' ' << cadence.remaining << ' ' << cadence.last_run_nearby << ' ' << cadence.short_release_phase
              << ' ' << static_cast<int>(phase_one.hurt_cycle) << ' ' << phase_one.latched_attack_age
              << ' ' << phase_one.fall_latched << ' ' << phase_one.waiting_for_fall << ' '
              << phase_one.attack_delay_gate << ' ' << (host.calls.empty() ? "-" : host.calls) << '\n';
}

bool bit(int value, int index) { return ((value >> index) & 1) != 0; }

}

int main() {
    Module7 module;
    Host host;
    std::string command;
    while (std::cin >> command) {
        host.calls.clear();
        if (command == "reset") {
            module = {};
            host = {};
            continue;
        }
        if (command == "stop") {
            module.deactivate(host.callbacks());
            print(module, host);
            continue;
        }
        if (command != "step") {
            return 1;
        }

        int flags = 0, configuration = 0, item = 0, slot = -1;
        int local_hurt = 0, target_id = -1, target_hurt = 0;
        double distance = 0;
        float velocity = 0;
        Module7Options options;
        if (!(std::cin >> host.now >> flags >> configuration >> options.cadence.mode >> options.right_mode >> item >>
              host.use_ticks >> host.mining >> host.block_hit >> slot >> host.window >> host.filter >> target_id >>
              target_hurt >> distance >> options.reach >> local_hurt >> velocity)) {
            return 1;
        }
        const Module7PhaseFiveFrame frame{bit(flags, 0), bit(flags, 1), bit(flags, 2), bit(flags, 3), bit(flags, 4),
                                         bit(flags, 5), bit(flags, 6), bit(flags, 7), bit(flags, 8)};
        options.cadence.short_release = bit(configuration, 0);
        options.weapon_only = bit(configuration, 1);
        options.hold_to_mine = bit(configuration, 2);
        options.shift_container_click = bit(configuration, 3);
        options.fast_container_click = bit(configuration, 4);
        options.wait_for_fall = bit(configuration, 5);
        options.require_right_down = bit(configuration, 6);
        options.extended_reach = bit(configuration, 7);
        options.left_rate = 12.5f;
        options.right_rate = 8.75f;
        host.item = static_cast<Module7HeldItem>(item);
        host.target = target_id == -1 ? std::nullopt : std::optional(Module7Target{target_id, target_hurt, distance * distance});
        host.slot = slot == -1 ? std::nullopt : std::optional(slot);

        if (bit(flags, 9)) {
            const auto nearest = host.target ? std::optional(target_hurt) : std::nullopt;
            module.phase_one({frame.interactable, frame.has_local_player, frame.has_world, frame.has_settings,
                              local_hurt, 115, 100, velocity, nearest});
        }
        module.phase_five(options, frame, host.callbacks(), host.sources());
        print(module, host);
    }
}
