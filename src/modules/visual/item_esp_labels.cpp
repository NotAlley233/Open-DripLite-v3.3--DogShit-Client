#include "item_esp_labels.hpp"

#include "hud_font_metrics.hpp"

#include <cstddef>
#include <cstdio>
#include <limits>

namespace opendrip {
namespace {

std::int32_t add_i32(std::int32_t first, std::int32_t second) noexcept {
    constexpr std::uint32_t sign_bit = 0x80000000u;
    const auto sum = static_cast<std::uint32_t>(first) + static_cast<std::uint32_t>(second);
    if (sum < sign_bit) {
        return static_cast<std::int32_t>(sum);
    }
    return std::numeric_limits<std::int32_t>::min() + static_cast<std::int32_t>(sum - sign_bit);
}

bool close_enough(const DroppedItemRecord& first, const DroppedItemRecord& second) noexcept {
    const double dx = first.position[0] - second.position[0];
    const double dy = first.position[1] - second.position[1];
    const double dz = first.position[2] - second.position[2];
    return dz * dz + (dy * dy + dx * dx) <= 0.25;
}

template <class Number>
Number mean(Number first, Number second, std::int32_t first_weight,
            std::int32_t second_weight, std::int32_t total_weight) noexcept {
    return (second * static_cast<Number>(second_weight) +
            first * static_cast<Number>(first_weight)) / static_cast<Number>(total_weight);
}

void merge(DroppedItemRecord& first, DroppedItemRecord& second) noexcept {
    first.amount = add_i32(first.amount, second.amount);
    second.amount = 0;

    const auto total = add_i32(first.weight, second.weight);
    for (std::size_t axis = 0; axis < 3; ++axis) {
        first.bounds_min[axis] = mean(first.bounds_min[axis], second.bounds_min[axis],
                                      first.weight, second.weight, total);
        first.bounds_max[axis] = mean(first.bounds_max[axis], second.bounds_max[axis],
                                      first.weight, second.weight, total);
        first.position[axis] = mean(first.position[axis], second.position[axis],
                                    first.weight, second.weight, total);
        first.previous_position[axis] = mean(first.previous_position[axis],
                                             second.previous_position[axis],
                                             first.weight, second.weight, total);
    }
    first.vertical_offset = mean(first.vertical_offset, second.vertical_offset,
                                 first.weight, second.weight, total);
    first.previous_vertical_offset = mean(first.previous_vertical_offset,
                                          second.previous_vertical_offset,
                                          first.weight, second.weight, total);
    first.weight = total;
    second.weight = 0;
}

DroppedItemLabel layout(const DroppedItemRecord& record, const std::array<double, 3>& origin,
                        const std::array<double, 3>& previous_origin) {
    DroppedItemLabel label{};
    label.argb = record.label_color;
    // The captured template is external. Use a decimal count in the four-byte buffer.
    const int length = std::snprintf(label.text.data(), label.text.size(), "%d",
                                     static_cast<int>(record.amount));
    if (length < 0 || static_cast<std::size_t>(length) >= label.text.size()) {
        label.text = {};
    }
    label.offset = {-0.5f * hud_text_width(label.text.data(), dropped_item_label_size),
                    -hud_text_line_height(dropped_item_label_size)};

    std::array<double, 3> half_size, bounds_offset;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        half_size[axis] = (record.bounds_max[axis] - record.bounds_min[axis]) * 0.5;
        bounds_offset[axis] = record.bounds_min[axis] - record.position[axis];
    }
    const auto& position = record.position;
    const auto& previous = record.previous_position;
    label.position = {
        position[0] + bounds_offset[0] + half_size[0] - origin[0],
        position[1] + record.vertical_offset + bounds_offset[1] + half_size[1] - origin[1],
        position[2] + bounds_offset[2] + half_size[2] - origin[2],
    };
    label.previous_position = {
        previous[0] + bounds_offset[0] + half_size[0] - previous_origin[0],
        previous[1] + record.previous_vertical_offset + bounds_offset[1] + half_size[1] -
            previous_origin[1],
        half_size[2] + bounds_offset[2] + previous[2] - previous_origin[2],
    };
    return label;
}

}

void group_dropped_item_labels(std::vector<DroppedItemRecord>& records) noexcept {
    for (auto& first : records) {
        if (first.amount == 0) {
            continue;
        }
        for (auto& second : records) {
            if (&first != &second && second.amount != 0 && first.grouping_id == second.grouping_id &&
                close_enough(first, second)) {
                merge(first, second);
            }
        }
    }
}

std::vector<DroppedItemLabel> layout_dropped_item_labels(
    const std::vector<DroppedItemRecord>& records, const std::array<double, 3>& origin,
    const std::array<double, 3>& previous_origin) {
    std::vector<DroppedItemLabel> labels;
    labels.reserve(records.size());
    for (const auto& record : records) {
        if (record.amount != 0) {
            labels.push_back(layout(record, origin, previous_origin));
        }
    }
    return labels;
}

}
