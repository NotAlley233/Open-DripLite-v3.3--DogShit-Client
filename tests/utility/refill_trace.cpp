#include "../../src/modules/utility/refill.hpp"

#include <cstdint>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>

namespace {

using namespace opendrip;

struct Host {
    std::string local, menu;
    std::ostringstream events;
    float health = 20.0f;
    double draw = 0.5;
    bool near_player = false;
    bool forward = false;

    static Host& get(void* context) { return *static_cast<Host*>(context); }

    static Module33Stack stack(char code) {
        if (code == '.') {
            return {};
        }
        return {true, code == 'E', code == 'F', code == 'S', code == 'M' || code == 'X',
                code == 'W', code == 'E' ? 0 : code == 'X' ? 64 : 1, code == 'E' ? 0 : code};
    }

    Module33RefillQueries queries() {
        Module33RefillQueries host{};
        host.context = this;
        host.binding_virtual_key = [](void*, int32_t binding) {
            if (binding == 10) return 69;
            if (binding == 2) return 87;
            if (binding == 0x1000) return 0;
            if (binding == 0x1001) return 130;
            return binding - 0x1000 + 0x31;
        };
        host.inventory_available = [](void* user) { return get(user).local != "-"; };
        host.inventory_stack = [](void* user, int32_t slot) { return stack(get(user).local.at(slot)); };
        host.menu_size = [](void* user) -> std::optional<int32_t> {
            const auto& value = get(user).menu;
            return value == "-" ? std::nullopt : std::optional(static_cast<int32_t>(value.size()));
        };
        host.menu_stack = [](void* user, int32_t slot) { return stack(get(user).menu.at(slot)); };
        host.current_health = [](void* user) -> std::optional<float> { return get(user).health; };
        host.nearby_player = [](void* user, float range) {
            auto& ctx = get(user);
            uint32_t bits = 0;
            std::memcpy(&bits, &range, sizeof(bits));
            ctx.events << " N " << bits;
            return ctx.near_player;
        };
        host.transfer_slot = [](void* user, int32_t slot, bool shift) {
            get(user).events << " T " << slot << ' ' << shift;
        };
        host.set_filter = [](void* user, int32_t index, int32_t value) {
            get(user).events << " F " << index << ' ' << value;
        };
        host.send_shift = [](void* user, bool modern, bool pressed) {
            get(user).events << " S " << modern << ' ' << pressed;
        };
        host.schedule_key = [](void* user, Module33KeyRoute route, int32_t key, bool pressed, uint64_t delay) {
            get(user).events << " K " << static_cast<int>(route) << ' ' << key << ' ' << pressed << ' ' << delay;
        };
        host.key_down = [](void* user, int32_t key) {
            auto& ctx = get(user);
            ctx.events << " P " << key;
            return ctx.forward;
        };
        host.random_unit = [](void* user) {
            auto& ctx = get(user);
            ctx.events << " R";
            return ctx.draw;
        };
        return host;
    }
};

} // namespace

int main() {
    Module33Refill module;
    for (std::string operation; std::cin >> operation;) {
        Module33RefillOptions options{};
        Module33RefillFrame frame{};
        Host host;
        unsigned flags, settings;
        int32_t key;
        bool pressed;
        uint32_t health_bits;
        if (!(std::cin >> frame.version >> frame.modern_input >> frame.now_ms >> flags >> settings
              >> options.item_mode >> options.speed >> options.trigger_key >> key >> pressed
              >> frame.partial_tick >> options.range >> health_bits >> host.near_player >> host.forward
              >> host.draw >> host.local >> host.menu)) {
            return 1;
        }
        std::memcpy(&host.health, &health_bits, sizeof(health_bits));
        frame.has_player = flags & 1;
        frame.has_world = flags & 2;
        frame.has_settings = flags & 4;
        frame.interactable = flags & 8;
        frame.inventory_open = flags & 16;
        options.shift_click = settings & 1;
        options.merge_stacks = settings & 2;
        options.automatic = settings & 4;
        options.extended_range = settings & 8;
        if (operation == "reset") {
            module = {};
        } else if (operation == "key") {
            module.key_event(options, key, pressed);
        } else if (operation == "phase2") {
            module.phase2(options, frame, host.queries());
        } else if (operation == "phase5") {
            module.phase5(options, frame, host.queries());
        } else if (operation == "stop") {
            module.deactivate(frame, host.queries());
        } else {
            return 2;
        }
        std::cout << module.eligible() << ' ' << module.active() << ' ' << module.filters_active()
                  << ' ' << module.attempts() << ' ' << module.capacity() << ' ' << module.last_menu_slot()
                  << host.events.str() << '\n';
    }
}
