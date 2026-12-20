#include "modules/visual/item_esp.hpp"

#include <iomanip>
#include <iostream>

namespace {

template <typename Value, std::size_t Count>
void read(std::array<Value, Count>& values) {
    for (auto& value : values) {
        std::cin >> value;
    }
}

template <typename Value, std::size_t Count>
void write(const std::array<Value, Count>& values) {
    for (const auto value : values) {
        std::cout << ' ' << value;
    }
}

}

int main() {
    opendrip::DroppedItems state;
    std::int32_t player_age{}, revision{};
    std::size_t count{};
    opendrip::DroppedItemConfig config;
    std::cout << std::hexfloat;
    while (std::cin >> player_age >> revision >> config.range >> count) {
        std::array<double, 3> origin{};
        read(origin);
        for (auto& category : config.categories) {
            std::cin >> category.enabled;
            read(category.rgb);
        }
        std::vector<opendrip::DroppedItemSample> items(count);
        for (auto& item : items) {
            read(item.bounds_min);
            read(item.bounds_max);
            read(item.position);
            read(item.previous_position);
            std::cin >> item.item_id >> item.amount >> item.age >> item.phase >> item.weapon >> item.bow;
        }
        if (!std::cin) {
            return 1;
        }
        state.update(player_age, revision, origin, items, config);
        std::cout << state.records().size() << '\n';
        for (const auto& item : state.records()) {
            std::cout << item.grouping_id << ' ' << item.amount << ' ' << item.label_color << ' ' << item.weight;
            write(item.bounds_min);
            write(item.bounds_max);
            write(item.position);
            write(item.previous_position);
            write(std::array<float, 4>{item.age, item.phase, item.vertical_offset, item.previous_vertical_offset});
            write(item.rgb);
            std::cout << '\n';
        }
    }
    return std::cin.eof() ? 0 : 1;
}
