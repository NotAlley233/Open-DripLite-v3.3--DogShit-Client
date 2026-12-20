#include "modules/combat/reach_hit.hpp"

#include <iostream>

int main() {
    opendrip::ReachHitState state;
    bool available;
    opendrip::ReachHitTarget target{};
    opendrip::ReachHitFrame frame{};
    opendrip::ReachHitPolicy policy{};
    target.position = {0, 0, 4};
    target.combo_alive = true;
    while (std::cin >> available >> target.id >> target.hurt_time >> frame.hurt_time >> frame.age >>
           frame.last_attack_age >> policy.combo_only >> policy.combo_limit) {
        const auto targets = available ? std::vector{target} : std::vector<opendrip::ReachHitTarget>{};
        std::cout << state.allow_combo(frame, targets, policy) << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
