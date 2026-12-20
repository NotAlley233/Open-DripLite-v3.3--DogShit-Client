#include "auto_totem.hpp"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using namespace opendrip;

namespace {

float from_bits(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

struct Binding {
    uint64_t deadline;
    int32_t key;
    bool pressed;
    bool scan_only;
};

struct Frame {
    OffhandTotemFrame host;
    bool scan_close = false;
    float health = 0;
    float maximum = 0;
    bool fire_resistance = false;
    bool regeneration = false;
    OffhandTotemStack offhand = OffhandTotemStack::unavailable;
    int32_t inventory_totem = -1;
    int32_t menu_totem = -1;
    bool forward_down = false;
    double draw = 0;
    bool empty_after_swap = false;
    int draws = 0;
    int forward_checks = 0;
    std::vector<int32_t> swaps;
    std::vector<Binding> windows;
    std::vector<Binding> bindings;

    bool open_inventory() {
        bindings.push_back({host.now_ms + 75, 10, true, false});
        bindings.push_back({host.now_ms + 125, 10, false, false});
        return true;
    }

    bool close_inventory() {
        auto& events = scan_close ? bindings : windows;
        const int32_t key = scan_close ? 10 : 0x1b;
        events.push_back({host.now_ms + 75, key, true, scan_close});
        events.push_back({host.now_ms + 125, key, false, scan_close});
        ++forward_checks;
        if (forward_down) {
            bindings.push_back({host.now_ms + 125, 2, true, false});
        }
        return true;
    }

    OffhandTotemQueries queries() {
        return {
            this,
            [](void* context) -> std::optional<OffhandTotemHealth> {
                return OffhandTotemHealth{static_cast<Frame*>(context)->health, true};
            },
            [](void* context) -> std::optional<OffhandTotemHealth> {
                return OffhandTotemHealth{static_cast<Frame*>(context)->maximum, true};
            },
            [](void* context) { return static_cast<Frame*>(context)->fire_resistance; },
            [](void* context) { return static_cast<Frame*>(context)->regeneration; },
            [](void* context) { return static_cast<Frame*>(context)->offhand; },
            [](void* context) { return static_cast<Frame*>(context)->offhand == OffhandTotemStack::empty; },
            [](void* context) { return static_cast<Frame*>(context)->inventory_totem >= 0; },
            [](void* context) { return static_cast<Frame*>(context)->menu_totem; },
            [](void* context) {
                auto& frame = *static_cast<Frame*>(context);
                ++frame.draws;
                return frame.draw;
            },
            [](void* context) { return static_cast<Frame*>(context)->open_inventory(); },
            [](void* context) { return static_cast<Frame*>(context)->close_inventory(); },
            [](void* context, int32_t slot) {
                auto& frame = *static_cast<Frame*>(context);
                frame.swaps.push_back(slot);
                if (frame.empty_after_swap) {
                    frame.offhand = OffhandTotemStack::empty;
                }
                return true;
            },
        };
    }
};

void write_trace(const OffhandTotem& totem, const Frame& frame) {
    std::cout << totem.timer_start_ms() << ' ' << totem.restore_slot() << ' ' << totem.pending_delay_ms() << ' '
              << totem.effect_ticks() << ' ' << totem.closing_inventory() << ' ' << totem.opened_inventory() << ' '
              << totem.swap_latched() << ' ' << frame.draws << ' ' << frame.forward_checks << ' ' << frame.swaps.size();
    for (const auto slot : frame.swaps) {
        std::cout << ' ' << slot << " 40 2";
    }
    std::cout << ' ' << frame.windows.size();
    for (const auto& event : frame.windows) {
        std::cout << ' ' << event.deadline << ' ' << event.key << ' ' << event.pressed << ' ' << event.scan_only << " 1";
    }
    std::cout << ' ' << frame.bindings.size();
    for (const auto& event : frame.bindings) {
        std::cout << ' ' << event.deadline << ' ' << event.key << ' ' << event.pressed << ' ' << event.scan_only;
    }
    std::cout << '\n';
}

} // namespace

int main() {
    OffhandTotem totem;
    std::string operation;
    while (std::cin >> operation) {
        Frame frame;
        auto& host = frame.host;
        OffhandTotemOptions options{};
        uint32_t health, maximum;
        int32_t offhand;
        std::cin >> host.version >> frame.scan_close >> host.now_ms >> host.has_player >> host.has_world
                 >> host.has_settings >> host.interactable >> host.inventory_open >> options.health_threshold
                 >> options.delay_ms >> options.restore >> health >> maximum >> frame.fire_resistance
                 >> frame.regeneration >> offhand >> frame.inventory_totem >> frame.menu_totem
                 >> frame.forward_down >> frame.draw >> frame.empty_after_swap;
        frame.health = from_bits(health);
        frame.maximum = from_bits(maximum);
        frame.offhand = static_cast<OffhandTotemStack>(offhand);
        if (operation == "step") {
            totem.step(options, host, frame.queries());
        } else if (operation == "deactivate") {
            totem.deactivate(host, frame.queries());
        } else if (operation == "reset") {
            totem = {};
        } else {
            return 1;
        }
        write_trace(totem, frame);
    }
}
