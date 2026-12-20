#include "auto_item.hpp"
#include "auto_item_selection.hpp"

#include <cstring>
#include <iostream>
#include <string>

using namespace opendrip;

namespace {

struct Frame {
    BlockingAxeSelectionHit crosshair{};
    bool crouch = false;
    bool mining = false;
    bool world_available = false;
    int32_t world_reads = 0;
    BlockingAxeWeaponBar weapon_bar;
    BlockingAxeToolBar tool_bar;

    static BlockingAxeSelectionHit hit(void* context) { return static_cast<Frame*>(context)->crosshair; }
    static bool crouching(void* context) { return static_cast<Frame*>(context)->crouch; }
    static bool digging(void* context) { return static_cast<Frame*>(context)->mining; }
    static BlockingAxeWeaponBar weapons(void* context) { return static_cast<Frame*>(context)->weapon_bar; }
    static std::optional<BlockingAxeToolBar> tools(void* context) {
        auto& frame = *static_cast<Frame*>(context);
        ++frame.world_reads;
        return frame.world_available ? std::optional{frame.tool_bar} : std::nullopt;
    }
};

float read_float(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

} // namespace

int main() {
    BlockingAxe axe;
    BlockingAxeSelection selection;
    std::string operation;
    while (std::cin >> operation) {
        std::vector<int32_t> writes;
        BlockingAxeSelectionDecision decision;
        Frame frame;
        if (operation == "key") {
            int32_t key;
            bool pressed;
            std::cin >> key >> pressed;
            if (key == 1) {
                selection.latch_attack(pressed);
            }
        } else if (operation == "clear") {
            axe.clear();
            selection.clear_attack();
        } else if (operation == "reset") {
            axe.reset();
            selection.reset();
        } else if (operation == "frame") {
            BlockingAxeSelectionOptions options;
            int32_t bucket, axe_decision, selected_slot, hit;
            bool axe_enabled;
            std::cin >> bucket >> axe_enabled >> axe_decision >> selected_slot >> options.weapons >> options.tools
                     >> options.require_crouch >> options.mining_delay >> frame.crouch >> frame.mining >> hit
                     >> frame.world_available;
            frame.crosshair = static_cast<BlockingAxeSelectionHit>(hit);
            for (std::size_t i = 0; i < frame.weapon_bar.size(); ++i) {
                bool weapon_present, tool_present;
                uint32_t damage, speed;
                int32_t sharpness, efficiency;
                std::cin >> weapon_present >> damage >> sharpness >> tool_present >> speed >> efficiency;
                if (weapon_present) {
                    frame.weapon_bar[i] = BlockingAxeWeapon{read_float(damage), sharpness};
                }
                if (tool_present) {
                    frame.tool_bar[i] = BlockingAxeTool{read_float(speed), efficiency};
                }
            }
            if (bucket == 0) {
                if (const auto choice = axe.apply(axe_enabled ? axe_decision : blocking_axe_no_slot, selected_slot)) {
                    writes.push_back(*choice);
                }
                if (!axe.active()) {
                    const BlockingAxeSelectionQueries queries{&frame, Frame::hit, Frame::crouching, Frame::digging,
                                                               Frame::weapons, Frame::tools};
                    decision = selection.step(options, queries);
                    if (decision.slot >= 0) {
                        writes.push_back(decision.slot);
                    }
                }
            }
        } else {
            return 1;
        }
        std::cout << static_cast<int>(decision.path) << ' ' << decision.slot << ' '
                  << selection.attack_latched() << ' ' << selection.mining_ticks() << ' '
                  << axe.active() << ' ' << frame.world_reads << ' ' << writes.size();
        for (int32_t write : writes) {
            std::cout << ' ' << write;
        }
        std::cout << '\n';
    }
}
