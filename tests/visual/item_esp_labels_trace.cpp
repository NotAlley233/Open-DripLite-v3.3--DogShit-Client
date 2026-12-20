#include "modules/visual/item_esp_labels.hpp"

#include <iomanip>
#include <iostream>
#include <limits>
#include <string>

namespace {

template <typename Value, std::size_t Count>
void read(std::array<Value, Count>& values) {
    for (auto& value : values) {
        std::string token;
        std::cin >> token;
        value = static_cast<Value>(std::stod(token));
    }
}

template <typename Value, std::size_t Count>
void print(const std::array<Value, Count>& values) {
    for (auto value : values) {
        std::cout << value << ' ';
    }
}

}

int main() {
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
    std::size_t record_count;
    unsigned passes;
    while (std::cin >> record_count >> passes) {
        std::array<double, 3> origin, previous_origin;
        read(origin);
        read(previous_origin);
        std::vector<opendrip::DroppedItemRecord> records(record_count);
        for (auto& record : records) {
            read(record.bounds_min);
            read(record.bounds_max);
            read(record.position);
            read(record.previous_position);
            std::cin >> record.age >> record.phase >> record.vertical_offset >>
                record.previous_vertical_offset >> record.grouping_id >> record.amount;
            read(record.rgb);
            std::cin >> record.label_color >> record.weight;
        }
        for (unsigned pass = 0; pass < passes; ++pass) {
            opendrip::group_dropped_item_labels(records);
            const auto labels = opendrip::layout_dropped_item_labels(records, origin, previous_origin);
            std::cout << labels.size() << '\n';
            for (const auto& record : records) {
                print(record.bounds_min);
                print(record.bounds_max);
                print(record.position);
                print(record.previous_position);
                std::cout << record.age << ' ' << record.phase << ' ' << record.vertical_offset << ' '
                          << record.previous_vertical_offset << ' ' << record.grouping_id << ' '
                          << record.amount << ' ';
                print(record.rgb);
                std::cout << record.label_color << ' ' << record.weight << '\n';
            }
            for (const auto& label : labels) {
                print(label.position);
                print(label.previous_position);
                print(label.offset);
                std::cout << label.argb << ' ' << std::quoted(label.text.data()) << '\n';
            }
        }
    }
}
