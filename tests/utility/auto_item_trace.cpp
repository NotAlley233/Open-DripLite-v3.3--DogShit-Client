#include "modules/utility/auto_item.hpp"

#include <iostream>
#include <string>

namespace {

constexpr int no_write = -3;

bool bit(unsigned flags, unsigned index) {
    return (flags & (1u << index)) != 0;
}

}

int main() {
    using namespace opendrip;
    BlockingAxe state;
    unsigned operation, filters, count;
    int32_t selected_slot;
    float yaw;
    while (std::cin >> operation >> selected_slot >> filters >> yaw >> count) {
        BlockingAxeFrame frame;
        frame.yaw = yaw;
        for (auto& usable : frame.usable_axes) {
            unsigned item;
            std::cin >> item;
            usable = item == 3;
        }
        for (unsigned index = 0; index < count; ++index) {
            BlockingAxeCandidate candidate;
            unsigned flags;
            std::string health;
            std::cin >> candidate.position[0] >> candidate.position[1] >> candidate.position[2] >> flags >> health;
            candidate.health = std::stof(health);
            candidate.dead = bit(flags, 0);
            candidate.local_player = bit(flags, 1);
            candidate.blocking = bit(flags, 2);
            candidate.listed = bit(flags, 3);
            candidate.teammate = (bit(filters, 1) && bit(flags, 4)) || (bit(filters, 2) && bit(flags, 5));
            candidate.classified = bit(flags, 6);
            frame.players.push_back(candidate);
        }
        const BlockingAxeOptions options{bit(filters, 0), bit(filters, 1) || bit(filters, 2), bit(filters, 3)};
        int32_t decision = no_write;
        std::optional<int32_t> write;
        if (operation == 0) {
            decision = select_blocking_axe(options, frame);
            write = state.apply(decision, selected_slot);
        } else if (operation == 1 || operation == 2) {
            state.clear();
        } else if (operation == 3) {
            state.reset();
        }
        std::cout << decision << ' ' << write.value_or(no_write) << ' ' << state.active() << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
