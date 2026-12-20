#include "modules/combat/auto_clicker_sampling.hpp"

#include <cstring>
#include <iostream>

int main() {
    using namespace opendrip;
    Module7Sampling sampling;
    char operation = 0;
    while (std::cin >> operation) {
        if (operation == 'S') {
            Module7SamplingSeeds seeds;
            for (auto& bank : seeds.rates) {
                std::cin >> bank.draw >> bank.steps >> bank.height >> bank.slope >> bank.pivot >> bank.refresh;
            }
            if (!(std::cin >> seeds.hold_fraction >> seeds.unit)) {
                return 1;
            }
            sampling.seed(seeds);
            continue;
        }

        double value;
        switch (operation) {
        case 'U':
            value = sampling.unit();
            break;
        case 'H':
            value = sampling.hold_fraction();
            break;
        case 'R': {
            unsigned bank = 0;
            uint64_t wall_millis = 0;
            if (!(std::cin >> bank >> wall_millis) || bank >= 4) {
                return 1;
            }
            value = sampling.rate_mix(static_cast<Module7Button>(bank % 2), bank >= 2, wall_millis);
            break;
        }
        default:
            return 1;
        }

        uint64_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        std::cout << bits << '\n';
    }
}
