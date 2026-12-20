#include "modules/utility/refill_inventory_hint.hpp"

#include <iostream>

int main() {
    using opendrip::hud_inventory_hint_visible;
    if (!hud_inventory_hint_visible(false, false, true)) {
        std::cerr << "disabled refill should leave the host hint visible\n";
        return 1;
    }
    if (!hud_inventory_hint_visible(true, true, true)) {
        std::cerr << "enabled warning should show the watched hint\n";
        return 1;
    }
    if (hud_inventory_hint_visible(true, false, true)) {
        std::cerr << "disabled warning should hide the watched hint\n";
        return 1;
    }
    if (!hud_inventory_hint_visible(true, false, false)) {
        std::cerr << "manual hint must not be gated by the refill warning\n";
        return 1;
    }
    std::cout << "refill-warning state passed\n";
    return 0;
}
