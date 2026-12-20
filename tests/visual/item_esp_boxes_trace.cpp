#include "modules/visual/item_esp_boxes.hpp"

#include <iomanip>
#include <iostream>
#include <limits>

namespace {

template <typename Value>
void print(const Value& value) {
    for (const auto element : value) {
        std::cout << ' ' << element;
    }
}

}

int main() {
    using namespace opendrip;
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    int32_t effect_mode, box_mode;
    while (std::cin >> effect_mode >> box_mode) {
        DroppedItemBoxView view{};
        DroppedItemRecord record{};
        std::cin >> view.partial >> view.eye_offset >> record.age >> record.phase;
        std::array<double, 3>* points[]{
            &record.bounds_min, &record.bounds_max, &record.position, &record.previous_position, &view.origin};
        for (const auto point : points) {
            for (auto& coordinate : *point) {
                std::cin >> coordinate;
            }
        }
        for (auto& channel : record.rgb) {
            std::cin >> channel;
        }
        std::array<double, 16> model_view{};
        for (auto& element : model_view) {
            std::cin >> element;
        }
        if (!std::cin) {
            return 1;
        }
        const auto style = dropped_item_box_style(effect_mode, box_mode);
        const auto box = layout_dropped_item_box(record, view, model_view, style);
        std::cout << style.composite_count;
        for (std::size_t index = 0; index < style.composite_count; ++index) {
            const auto& pass = style.composite[index];
            std::cout << ' ' << pass.alpha << ' ' << pass.alpha_scale << ' ' << pass.outline_width << ' '
                      << pass.outline_only;
        }
        print(box.color);
        print(box.model_view);
        for (const auto& region : box.cull) {
            print(region.minimum);
            print(region.maximum);
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
