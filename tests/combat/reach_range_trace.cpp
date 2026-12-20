#include "modules/combat/reach_range.hpp"

#include <cstring>
#include <iostream>

namespace {

float as_float(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void print_range(const opendrip::ReachRange& range) {
    const auto value = range.published_range();
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    std::cout << bits << '\n';
}

}

int main() {
    uint32_t seed;
    if (!(std::cin >> seed)) {
        return 1;
    }
    opendrip::ReachRange range;
    range.seed(seed);
    print_range(range);

    uint64_t now;
    bool disable, enabled;
    unsigned available;
    uint32_t minimum, maximum;
    while (std::cin >> now >> disable >> enabled >> available >> minimum >> maximum) {
        if (disable) {
            range.disable();
        } else {
            range.on_phase1(now, available == 7, enabled, as_float(minimum), as_float(maximum));
        }
        print_range(range);
    }
    return std::cin.eof() ? 0 : 1;
}
