#include "modules/settings/options.hpp"

#include <iostream>

int main() {
    using namespace opendrip;
    int version, operation, refs, interactive, toggles, tracked;
    struct Frame {
        bool inventory, food, window;
        int slot, remaining, right_word;
        const char* actions[5]{};
        int action_count = 0;
    } frame;
    bool latched;
    while (std::cin >> version >> operation >> refs >> interactive >> toggles >> frame.inventory >> frame.slot >>
           frame.food >> frame.remaining >> frame.right_word >> frame.window >> tracked >> latched) {
        frame.action_count = 0;
        Module28 state(tracked, latched);
        const Module28Host host{
            &frame,
            {&frame, [](void* context, bool pressed) {
                auto& input = *static_cast<Frame*>(context);
                if (input.window) {
                    input.actions[input.action_count++] = pressed ? "down" : "up";
                }
                return input.window;
            }, [](void* context) { return (static_cast<Frame*>(context)->right_word & 0x8000) != 0; }},
            [](void* context) -> std::optional<Module28Food> {
                const auto& input = *static_cast<Frame*>(context);
                return input.inventory ? std::optional(Module28Food{input.slot, input.food, input.remaining})
                                       : std::nullopt;
            },
            [](void* context) { auto& input = *static_cast<Frame*>(context); input.actions[input.action_count++] = "jump"; },
            [](void* context) { auto& input = *static_cast<Frame*>(context); input.actions[input.action_count++] = "miss"; },
            [](void* context) { auto& input = *static_cast<Frame*>(context); input.actions[input.action_count++] = "destroy"; },
        };
        if (operation == 1) {
            state.stop(host.buttons);
        } else {
            state.phase_one(version, refs == 7 && interactive,
                            {bool(toggles & 1), bool(toggles & 2), bool(toggles & 4)}, host);
        }
        std::cout << state.tracked_slot() << ' ' << state.right_latched();
        for (int index = 0; index < frame.action_count; ++index) {
            std::cout << ' ' << frame.actions[index];
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
