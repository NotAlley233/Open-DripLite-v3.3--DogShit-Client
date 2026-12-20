#pragma once

#include "item_esp.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace opendrip {

inline constexpr float dropped_item_label_size = 9.0f;

struct DroppedItemLabel {
    std::array<double, 3> position, previous_position;
    std::array<double, 2> offset;
    std::array<char, 4> text;
    std::uint32_t argb;
};

void group_dropped_item_labels(std::vector<DroppedItemRecord>& records) noexcept;

std::vector<DroppedItemLabel> layout_dropped_item_labels(
    const std::vector<DroppedItemRecord>& records, const std::array<double, 3>& origin,
    const std::array<double, 3>& previous_origin);

}
