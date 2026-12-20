#pragma once

#include "item_esp_boxes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace opendrip {

struct PlayerSkeletonRecord;

struct PlayerBoxSettings {
    std::int32_t mode = 0;
    std::int32_t effect_mode = 1;
    std::int32_t distance_limit = 0;
    float outline_width = 1.f;
    bool show_invisible = false;
    bool hide_excluded = false;
    bool fixed_gpu_rgb = true;
    std::array<float, 3> rgb{};
    std::array<float, 3> associated_rgb{};
    std::optional<std::array<float, 3>> roster_rgb;
    std::optional<std::array<float, 3>> teammate_rgb;
};

struct PlayerBoxStyle {
    std::array<DroppedItemBoxPass, 2> composite{};
    std::size_t composite_count = 0;
};

struct PlayerBox {
    // Column-major transform from the [0, 1] cube into camera-relative space.
    std::array<double, 16> model;
    std::array<float, 4> color;
};

PlayerBoxStyle player_box_style(const PlayerBoxSettings& settings);
std::optional<PlayerBox> layout_player_box(const PlayerSkeletonRecord& record,
                                           const std::array<std::array<float, 4>, 6>& frustum,
                                           const PlayerBoxSettings& settings);
std::array<float, 4> player_box_gpu_color(const PlayerSkeletonRecord& record,
                                         const std::array<float, 3>& dynamic_rgb,
                                         const PlayerBoxSettings& settings);
const std::array<float, 3>& select_player_box_rgb(const PlayerSkeletonRecord& record,
                                                 const std::array<float, 3>& base_rgb,
                                                 const std::array<float, 3>& associated_rgb,
                                                 const std::optional<std::array<float, 3>>& roster_rgb,
                                                 const std::optional<std::array<float, 3>>& teammate_rgb);
std::int32_t player_box_range_squared(std::int32_t distance);

}
