#include "auto_soup.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <string>

using namespace opendrip;

namespace {

float from_bits(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

struct Frame {
    int32_t selected = -1;
    float current = 0;
    float maximum = 0;
    bool current_cached = false;
    bool maximum_cached = false;
    std::array<int, 9> hotbar{};
    std::array<double, 4> random{};
    unsigned selected_reads = 0;
    unsigned current_reads = 0;
    unsigned maximum_reads = 0;
    std::size_t random_reads = 0;

    int32_t find(int kind) const {
        const auto item = std::find(hotbar.begin(), hotbar.end(), kind);
        return item == hotbar.end() ? -1 : static_cast<int32_t>(item - hotbar.begin());
    }

    MushroomStewQueries queries() {
        return {
            this,
            [](void* context) {
                auto& frame = *static_cast<Frame*>(context);
                ++frame.selected_reads;
                return frame.selected;
            },
            [](void* context) -> std::optional<MushroomStewHealth> {
                auto& frame = *static_cast<Frame*>(context);
                frame.current_reads += !frame.current_cached;
                return MushroomStewHealth{frame.current, frame.current_cached};
            },
            [](void* context) -> std::optional<MushroomStewHealth> {
                auto& frame = *static_cast<Frame*>(context);
                frame.maximum_reads += !frame.maximum_cached;
                return MushroomStewHealth{frame.maximum, frame.maximum_cached};
            },
            [](void* context) { return static_cast<Frame*>(context)->find(1); },
            [](void* context) { return static_cast<Frame*>(context)->find(2); },
            [](void* context) {
                auto& frame = *static_cast<Frame*>(context);
                return frame.random.at(frame.random_reads++);
            },
        };
    }
};

void trace_effects(const std::optional<MushroomStewPlan>& plan) {
    if (!plan) {
        std::cout << " 0 0 0";
        return;
    }
    const bool select = plan->previous_slot != plan->stew_slot;
    std::cout << ' ' << select;
    if (select) {
        std::cout << ' ' << plan->stew_slot;
    }
    const bool restore = plan->restore && plan->restore->slot >= 0 && plan->restore->slot <= 8;
    std::cout << ' ' << (restore ? 3 : 2) << ' ' << plan->use_down_ms << " 2 1 0 1 "
              << plan->use_up_ms << " 2 0 0 1";
    if (restore) {
        std::cout << ' ' << plan->restore->delay_ms << ' ' << (0x31 + plan->restore->slot) << " 1 0 1";
    }
    if (plan->drop_ms) {
        std::cout << " 2 " << *plan->drop_ms << " 9 1 0 " << *plan->drop_ms << " 9 0 0";
    } else {
        std::cout << " 0";
    }
}

} // namespace

int main() {
    MushroomStew stew;
    std::string operation;
    while (std::cin >> operation) {
        MushroomStewOptions options{};
        Frame frame;
        bool consumed = false;
        std::optional<MushroomStewPlan> plan;
        if (operation == "frame") {
            bool interactable, inventory;
            uint32_t current, maximum;
            std::cin >> interactable >> inventory >> options.mode >> options.virtual_key >> options.health_threshold
                     >> options.delay_ticks >> options.drop_bowl >> frame.selected >> current >> maximum
                     >> frame.current_cached >> frame.maximum_cached;
            frame.current = from_bits(current);
            frame.maximum = from_bits(maximum);
            for (auto& slot : frame.hotbar) {
                std::cin >> slot;
            }
            for (auto& draw : frame.random) {
                std::cin >> draw;
            }
            plan = stew.step(options, frame.queries(), interactable, inventory);
        } else if (operation == "key") {
            int32_t key;
            bool was_down, pressed;
            std::cin >> options.mode >> options.virtual_key >> key >> was_down >> pressed;
            consumed = stew.key(options, key, was_down, pressed);
        } else if (operation == "reset") {
            stew.reset();
        } else {
            return 1;
        }
        std::cout << consumed << ' ' << stew.armed() << ' ' << stew.saved_slot() << ' ' << stew.last_stew_slot() << ' '
                  << float_bits(stew.last_health()) << ' ' << frame.selected_reads << ' ' << frame.current_reads << ' '
                  << frame.maximum_reads << ' ' << frame.random_reads;
        trace_effects(plan);
        std::cout << '\n';
    }
}
