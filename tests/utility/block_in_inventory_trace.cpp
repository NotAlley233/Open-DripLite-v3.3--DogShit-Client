#include "block_in_inventory.hpp"

#include <iostream>
#include <string>

using namespace opendrip;

namespace {

constexpr int32_t absent_slot = -999;

Module39InventoryFrame read_frame() {
    Module39InventoryFrame frame;
    int block = 0;
    int offhand = 0;
    std::cin >> frame.available >> frame.selected_slot >> frame.selected.registry_id >> block >>
        frame.selected.excludes_offhand_by_type >> frame.selected.splash_potion >> offhand;
    frame.selected.block = static_cast<Module39BlockItem>(block);
    frame.offhand = static_cast<Module39BlockItem>(offhand);
    for (auto& slot : frame.hotbar) {
        std::cin >> block;
        slot = static_cast<Module39BlockItem>(block);
    }
    return frame;
}

}

int main() {
    int selection = 0;
    std::cin >> selection;
    const auto version = selection == 15 ? Module39InventoryVersion::legacy : Module39InventoryVersion::modern;
    Module39Inventory inventory;
    std::string operation;
    while (std::cin >> operation) {
        bool result = false;
        std::optional<int32_t> slot;
        if (operation == "id") {
            int32_t id = 0;
            std::cin >> id;
            result = module39_excludes_offhand_id(version, id);
        } else if (operation == "eligible") {
            result = module39_has_usable_block(version, read_frame());
        } else if (operation == "prepare") {
            const auto decision = inventory.prepare(version, read_frame());
            result = decision.ready;
            slot = decision.select_slot;
        } else if (operation == "start") {
            std::string setting;
            std::string draw;
            std::cin >> setting >> draw;
            inventory.start(std::stof(setting), std::stod(draw));
        } else if (operation == "restore") {
            int state = 0;
            int32_t selected = absent_slot;
            std::cin >> state >> selected;
            std::optional<int32_t> selected_slot;
            if (selected != absent_slot) {
                selected_slot = selected;
            }
            slot = inventory.restore(static_cast<Module39State>(state), selected_slot);
            result = slot.has_value();
        } else if (operation == "reset") {
            inventory.reset();
        } else {
            return 1;
        }
        std::cout << result << ' ' << slot.value_or(absent_slot) << ' ' << inventory.has_pending_restore() << '\n';
    }
}
