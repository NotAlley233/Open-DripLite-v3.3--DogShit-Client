#include "jvm/scheduled_window_route.hpp"
#include "modules/movement/bridge_assist.hpp"

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>

namespace {

constexpr uint32_t extended_control = 0xe01d0001;

struct Observation {
    int32_t revision;
    int32_t key;
    uint16_t physical;
    int32_t main;
    bool offhand;
    bool binding;
    unsigned int movement;
    opendrip::Module13Geometry geometry;
    int default_block;
    std::map<std::array<int32_t, 3>, int> blocks;
    std::ostringstream events;
    opendrip::ScheduledWindowRoute* route = nullptr;
};

uint32_t float_bits(float value) {
    static_assert(sizeof(value) == sizeof(uint32_t));
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

bool mapped(const Observation& observation) {
    return observation.key == 42 || observation.key == 54 || observation.key == 57 ||
           observation.key == 157 || observation.key == 197 || observation.key == 1001;
}

std::optional<bool> physical_sneak(void* context) {
    const auto& observation = *static_cast<Observation*>(context);
    if (!mapped(observation)) {
        return std::nullopt;
    }
    return (observation.physical & 0x8000) != 0;
}

bool set_sneak(void* context, bool pressed) {
    auto& observation = *static_cast<Observation*>(context);
    if (observation.revision == 54 && !mapped(observation)) {
        return false;
    }
    observation.events << " key " << pressed;
    if (observation.route) {
        constexpr opendrip::WindowBindingMessages key{VK_RCONTROL, {WM_KEYDOWN, 0, extended_control},
                                                       {WM_KEYUP, 0, extended_control | 0xc0000000}, true};
        return observation.route->set_sneak(key, pressed);
    }
    return true;
}

bool binding_pressed(void* context, int32_t slot) {
    const auto& observation = *static_cast<Observation*>(context);
    if (slot == 7) {
        return observation.binding;
    }
    if (slot < 2 || slot > 5) {
        std::abort();
    }
    return (observation.movement & (1u << (slot - 2))) != 0;
}

opendrip::Module13MainHand main_hand(void* context) {
    switch (static_cast<Observation*>(context)->main) {
    case 1:
        return opendrip::Module13MainHand::Block;
    case 2:
        return opendrip::Module13MainHand::SuppressOffhand;
    default:
        return opendrip::Module13MainHand::Other;
    }
}

bool offhand_block(void* context) {
    const auto& observation = *static_cast<Observation*>(context);
    if (observation.main == 1 || observation.main == 2) {
        std::abort();
    }
    return observation.offhand;
}

bool geometry(void* context, bool needs_movement_speed, opendrip::Module13Geometry& geometry) {
    const auto& observation = *static_cast<Observation*>(context);
    const unsigned int movement = observation.movement;
    const bool forward = (movement & 1) != ((movement >> 2) & 1);
    const bool sideways = ((movement >> 1) & 1) != ((movement >> 3) & 1);
    if (needs_movement_speed != (forward || sideways)) {
        std::abort();
    }
    geometry = observation.geometry;
    return true;
}

std::optional<bool> block_is_air(void* context, int32_t x, int32_t y, int32_t z) {
    auto& observation = *static_cast<Observation*>(context);
    observation.events << " block " << x << ' ' << y << ' ' << z;
    const auto block = observation.blocks.find({x, y, z});
    const int material = block == observation.blocks.end() ? observation.default_block : block->second;
    if (material == 0) {
        return std::nullopt;
    }
    return material == 1 || material == 2;
}

struct WindowObservation {
    int presses = 0;
    int releases = 0;
};

LRESULT CALLBACK receive_key(HWND window, UINT message, WPARAM key, LPARAM payload) {
    if (message == WM_KEYDOWN || message == WM_KEYUP) {
        auto& received = *reinterpret_cast<WindowObservation*>(GetWindowLongPtrA(window, GWLP_USERDATA));
        if (key != 0 || payload != static_cast<LPARAM>(static_cast<int32_t>(extended_control))) {
            std::abort();
        }
        ++(message == WM_KEYDOWN ? received.presses : received.releases);
        return 0;
    }
    return DefWindowProcA(window, message, key, payload);
}

bool check_window_cleanup() {
    using namespace opendrip;
    const auto window = CreateWindowExA(0, "STATIC", "", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!window) {
        return false;
    }
    WindowObservation received;
    SetWindowLongPtrA(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&received));
    SetWindowLongPtrA(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(receive_key));
    ScheduledWindowRoute route;
    route.capture(window);
    Observation observation{};
    observation.revision = 54;
    observation.key = 157;
    observation.main = 1;
    observation.route = &route;
    const Module13Host host{&observation, physical_sneak, set_sneak, binding_pressed,
                           main_hand, offhand_block, geometry, block_is_air};
    Module13 module;
    Module13Frame frame{true, true, true, true, true, 70.0f};
    module.phase_one({}, frame, host);
    frame.input_available = false;
    module.deactivate(frame, host);
    const bool blocked = module.state().key_down && received.presses == 1 && received.releases == 0;
    const bool released = route.clear_sneak(true);
    if (released) {
        module.window_press_released();
    }
    const bool cleaned = !module.state().key_down && received.presses == 1 && received.releases == 1;
    const bool released_again = route.clear_sneak(true);
    frame.input_available = true;
    module.phase_one({}, frame, host);
    const bool recovered = module.state().key_down && received.presses == 2 && received.releases == 1;
    route.capture(nullptr);
    DestroyWindow(window);
    return blocked && released && cleaned && !released_again && recovered && received.releases == 2;
}

}

int main(int argc, char** argv) {
    using namespace opendrip;
    if (argc == 2 && std::strcmp(argv[1], "--window-cleanup") == 0) {
        return check_window_cleanup() ? 0 : 1;
    }
    int32_t revision;
    uint32_t seed;
    if (!(std::cin >> revision >> seed)) {
        return 1;
    }
    Module13 module(seed);
    bool reset;
    while (std::cin >> reset) {
        Module13Options options;
        Module13Frame frame;
        Observation observation{};
        observation.revision = revision;
        int operation;
        int references;
        size_t count;
        auto& motion = observation.geometry;
        if (!(std::cin >> operation >> references >> frame.input_available >> options.mode
              >> options.require_physical_sneak >> options.require_on_ground >> options.release_delay
              >> options.edge_distance >> observation.physical >> observation.key >> frame.on_ground
              >> frame.pitch >> observation.main >> observation.offhand >> observation.binding
              >> observation.movement >> motion.sneaking >> motion.movement_speed >> motion.yaw
              >> motion.position[0] >> motion.position[1] >> motion.position[2]
              >> motion.velocity_x >> motion.velocity_z >> motion.bounds_min_y >> observation.default_block
              >> count)) {
            return 1;
        }
        frame.player_available = (references & 1) != 0;
        frame.world_available = (references & 2) != 0;
        frame.settings_available = (references & 4) != 0;
        for (size_t index = 0; index < count; ++index) {
            std::array<int32_t, 3> cell;
            int material;
            if (!(std::cin >> cell[0] >> cell[1] >> cell[2] >> material)) {
                return 1;
            }
            observation.blocks.emplace(cell, material);
        }
        if (reset) {
            module = Module13(seed);
        }
        const Module13Host host{
            &observation, physical_sneak, set_sneak, binding_pressed,
            main_hand, offhand_block, geometry, block_is_air,
        };
        if (operation == 1) {
            module.reset(frame, host);
        } else if (operation == 2) {
            module.deactivate(frame, host);
        } else {
            module.phase_one(options, frame, host);
        }
        const auto& state = module.state();
        std::cout << state.holding_block << ' ' << state.auto_sneak << ' ' << state.key_down << ' '
                  << state.physical_down << ' ' << state.binding_down << ' ' << state.input_counter << ' '
                  << state.release_ticks << ' ' << float_bits(state.edge_distance)
                  << observation.events.str() << " end\n";
    }
    return std::cin.eof() ? 0 : 1;
}
