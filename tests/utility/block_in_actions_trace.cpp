#include "../../src/modules/utility/block_in_actions.hpp"

#include <array>
#include <cstring>
#include <iostream>
#include <string>

using namespace opendrip;

namespace {

uint32_t bits(float value) {
    uint32_t result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

struct Trace {
    std::array<bool, 7> bindings{};
    std::optional<Module39Cell> hit;
    Module39ActionHost host{
        this,
        [](void* context, Module39Angles aim, double distance, float partial) {
            std::cout << "ray " << bits(aim.yaw) << ' ' << bits(aim.pitch) << ' '
                      << distance << ' ' << bits(partial) << ' ';
            return static_cast<Trace*>(context)->hit;
        },
        [](void*, float x, float y) { std::cout << "turn " << bits(x) << ' ' << bits(y) << ' '; },
        [](void* context, Module39Binding binding) { return static_cast<Trace*>(context)->bindings[static_cast<int>(binding)]; },
        [](void* context, Module39Binding binding, bool down) {
            static_cast<Trace*>(context)->bindings[static_cast<int>(binding)] = down;
            std::cout << "key " << static_cast<int>(binding) << ' ' << down << ' ';
        },
        [](void*, Module39Binding binding) { std::cout << "restore " << static_cast<int>(binding) << ' '; },
        [](void*, Module39Binding binding, bool suppress) {
            std::cout << "override " << static_cast<int>(binding) << ' ' << suppress << ' ';
        },
        [](void*, uint32_t delay) { std::cout << "release " << delay << ' '; },
    };
};

void read_frame(Module39ActionFrame& frame) {
    std::cin >> frame.modern >> frame.angles.yaw >> frame.angles.pitch >> frame.elapsed;
}

}

int main() {
    Trace trace;
    Module39Actions actions{117};
    std::string event;
    while (std::cin >> event) {
        if (event == "sensitivity" || event == "speed") {
            float value;
            std::cin >> value;
            if (event == "sensitivity") {
                actions.sample_sensitivity(value);
            } else {
                actions.sample_speed(value);
            }
        } else if (event == "begin") {
            actions.begin();
        } else if (event == "reset") {
            actions.reset(trace.host);
        } else if (event == "movement") {
            bool active, suppress;
            std::cin >> active >> suppress;
            actions.stage_one_movement(active, suppress, trace.host);
        } else if (event == "center") {
            TrajectoryPosition position{};
            float yaw;
            unsigned mask;
            std::cin >> position[0] >> position[2] >> yaw >> mask;
            for (std::size_t i = 1; i < trace.bindings.size(); ++i) {
                trace.bindings[i] = (mask & (1u << i)) != 0;
            }
            const bool centered = actions.center(position, {0, 0, 0}, yaw, trace.host);
            std::cout << "center " << centered << ' ';
        } else if (event == "use") {
            actions.press_use(trace.host);
        } else if (event == "turn") {
            Module39ActionFrame frame{};
            Module39Angles target{};
            read_frame(frame);
            std::cin >> target.yaw >> target.pitch;
            const auto step = actions.restore_view(frame, target, trace.host);
            std::cout << "step " << static_cast<int>(step) << ' ';
        } else if (event == "aim") {
            Module39ActionFrame frame{};
            Module39Target target{};
            bool pending;
            int hit;
            read_frame(frame);
            std::cin >> pending >> hit >> frame.partial_tick >> frame.eye_height;
            for (double& axis : frame.previous_position) {
                std::cin >> axis;
            }
            for (double& axis : frame.position) {
                std::cin >> axis;
            }
            for (int32_t& axis : target.cell) {
                std::cin >> axis;
            }
            for (double& axis : target.local_hit) {
                std::cin >> axis;
            }
            trace.hit.reset();
            if (hit != 0) {
                trace.hit = target.cell;
                (*trace.hit)[0] += hit == 2;
            }
            const auto step = actions.update_view(frame, target, pending, trace.host);
            std::cout << "step " << static_cast<int>(step) << ' ';
        } else {
            return 1;
        }
        std::cout << "end\n";
    }
    return std::cin.eof() ? 0 : 1;
}
