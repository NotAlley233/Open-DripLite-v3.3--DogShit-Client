#include "modules/utility/block_in_interlock.hpp"

#include <iostream>
#include <string>

int main() {
    using namespace opendrip;

    Module39Interlock interlock;
    std::string event;
    while (std::cin >> event) {
        unsigned result = 0;
        if (event == "key") {
            int32_t key, activation_key;
            bool was_down, pressed;
            if (!(std::cin >> key >> activation_key >> was_down >> pressed)) {
                return 1;
            }
            result = interlock.handle_key(key, activation_key, was_down, pressed);
        } else if (event == "stage") {
            unsigned phase, frame_flags;
            bool on_ground, eligible, target_changed, restore_completed, at_center;
            if (!(std::cin >> phase >> frame_flags >> on_ground >> eligible >> target_changed >> restore_completed
                  >> at_center)) {
                return 1;
            }
            const auto stage = phase == 1 ? Module39Stage::one : Module39Stage::four;
            if (interlock.begin_stage(stage, frame_flags == 0x0f, eligible)) {
                if (stage == Module39Stage::one) {
                    const auto action = interlock.dispatch_stage_one(on_ground);
                    result = static_cast<unsigned>(action);
                    if (action == Module39StageOneAction::center) {
                        const double position = at_center ? 0.5 : 0.0;
                        interlock.sample_center(position, position, 0, 0);
                        if (interlock.centered()) {
                            interlock.advance(false);
                        }
                    }
                } else {
                    const auto action = interlock.dispatch_stage_four(target_changed);
                    result = static_cast<unsigned>(action);
                    if (action == Module39StageFourAction::restore_view && restore_completed) {
                        interlock.advance(false);
                    }
                }
            }
        } else if (event == "center") {
            std::string player_x, player_z;
            int32_t block_x, block_z;
            if (!(std::cin >> player_x >> player_z >> block_x >> block_z)) {
                return 1;
            }
            interlock.sample_center(std::stod(player_x), std::stod(player_z), block_x, block_z);
        } else if (event == "advance") {
            bool restore_view;
            if (!(std::cin >> restore_view)) {
                return 1;
            }
            interlock.advance(restore_view);
        } else if (event == "reset") {
            interlock.reset();
        } else {
            return 1;
        }
        std::cout << static_cast<unsigned>(interlock.state()) << ' ' << interlock.blocks_axe_switch() << ' '
                  << interlock.centered() << ' ' << result << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
