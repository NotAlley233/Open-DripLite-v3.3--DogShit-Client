#include "../../src/modules/shared/container_input.hpp"
#include "../../src/modules/utility/chest_stealer_transfer.hpp"

#include <iostream>
#include <sstream>
#include <string>

namespace {

using namespace opendrip;

struct Host {
    std::string local, menu;
    bool supported = true;
    int32_t title = -1;
    bool forward = true;
    uint64_t now = 0;
    double draw = 0.5;
    std::ostringstream events;

    static Host& get(void* context) { return *static_cast<Host*>(context); }

    static Module15TransferStack stack(char code) {
        if (code == '.') {
            return {};
        }
        return {true, code == 'E', code == 'W', code == 'E' ? 0 : code == 'X' ? 64 : 1,
                code == 'W' ? 1 : 64, code == 'E' ? 0 : (code == 'X' ? 'M' : code)};
    }

    static Module15TransferStack at(const std::string& entries, int32_t slot) {
        const auto index = static_cast<std::size_t>(slot);
        return index < entries.size() && entries != "-" ? stack(entries[index]) : Module15TransferStack{};
    }

    Module15TransferQueries queries() {
        Module15TransferQueries host{};
        host.context = this;
        host.binding_virtual_key = [](void*, int32_t binding) {
            if (binding == 10) return 69;
            if (binding == 2) return 87;
            if (binding == 0x1000) return 0;
            if (binding == 0x1001) return 130;
            return binding - 0x1000 + 0x31;
        };
        host.inventory_available = [](void* user) { return get(user).local != "-"; };
        host.inventory_stack = [](void* user, int32_t slot) { return at(get(user).local, slot); };
        host.supported_container = [](void* user) { return get(user).supported; };
        host.matches_container_title = [](void* user) -> std::optional<bool> {
            const auto title = get(user).title;
            return title < 0 ? std::nullopt : std::optional(title != 0);
        };
        host.read_plan = [](void* user, std::vector<Module15Item>& source, std::vector<Module15Item>&) {
            const auto& ctx = get(user);
            if (ctx.menu == "-" || ctx.local == "-") {
                return false;
            }
            for (std::size_t index = 0; index < ctx.menu.size(); ++index) {
                const auto item = stack(ctx.menu[index]);
                if (item.present && !item.empty) {
                    source.push_back({static_cast<int32_t>(index), 12, item.registry_id, item.count, 0.0f, 0, 0});
                }
            }
            return true;
        };
        host.menu_available = [](void* user) { return get(user).menu != "-"; };
        host.menu_stack = [](void* user, int32_t slot) { return at(get(user).menu, slot); };
        host.transfer_slot = [](void* user, int32_t slot, bool shift) { get(user).events << " T " << slot << ' ' << shift; };
        host.set_filter = [](void* user, int32_t index, int32_t value) { get(user).events << " F " << index << ' ' << value; };
        host.send_shift = [](void* user, bool modern, bool pressed) { get(user).events << " S " << modern << ' ' << pressed; };
        host.schedule_key = [](void* user, ContainerKeyRoute route, int32_t key, bool pressed, uint64_t delay) {
            get(user).events << " K " << static_cast<int>(route) << ' ' << key << ' ' << pressed << ' ' << delay;
        };
        host.key_down = [](void* user, int32_t key) {
            auto& ctx = get(user);
            ctx.events << " P " << key;
            return ctx.forward;
        };
        host.clock_ms = [](void* user) {
            auto& ctx = get(user);
            ctx.events << " C";
            return ctx.now;
        };
        host.random_unit = [](void* user) {
            auto& ctx = get(user);
            ctx.events << " R";
            return ctx.draw;
        };
        return host;
    }
};

}

int main() {
    Module15Transfer module;
    for (std::string operation; std::cin >> operation;) {
        Module15TransferOptions options;
        Module15TransferFrame frame;
        Host host;
        unsigned flags = 0, settings = 0;
        int32_t key = 0;
        bool pressed = false;
        if (!(std::cin >> frame.version >> frame.modern_input >> frame.now_ms >> flags >> settings >> options.speed >>
              key >> pressed >> frame.partial_tick >> host.draw >> host.forward >> host.supported >> host.title >>
              host.local >> host.menu)) {
            return 1;
        }
        host.now = frame.now_ms;
        frame.has_player = (flags & 1) != 0;
        frame.has_world = (flags & 2) != 0;
        frame.has_settings = (flags & 4) != 0;
        frame.inventory_open = (flags & 8) != 0;
        frame.container_open = (flags & 16) != 0;
        options.shift_click = (settings & 1) != 0;
        options.title_filter = (settings & 2) != 0;
        if (operation == "reset") {
            module = {};
        } else if (operation == "key") {
            module.key_event(key, pressed);
        } else if (operation == "phase2") {
            module.phase2(options, frame, host.queries());
        } else if (operation == "phase5") {
            module.phase5(options, frame, host.queries());
        } else if (operation == "stop") {
            module.deactivate(frame, host.queries());
        } else {
            return 2;
        }

        std::cout << module.active() << ' ' << module.has_plan() << ' ' << module.filters_active() << ' '
                  << module.physical_shift_down() << ' ' << module.synthetic_shift_down() << ' '
                  << module.resumed_forward() << ' ' << module.close_requested() << ' ' << module.delayed_shift_release()
                  << ' ' << module.attempts() << ' ' << module.capacity() << ' ' << module.last_menu_slot()
                  << ' ' << module.step_started_ms() << ' ' << module.step_delay_ms() << host.events.str() << '\n';
    }
}
