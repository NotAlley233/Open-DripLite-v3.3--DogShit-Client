#include "player_esp_boxes.hpp"

#include "player_esp_skeleton.hpp"

#include <limits>

namespace opendrip {
namespace {

using Point = std::array<double, 3>;
using Frustum = std::array<std::array<float, 4>, 6>;

bool visible(const Point& center, const Frustum& frustum) {
    const std::array<double, 2> xs{center[0] - 0.3, center[0] + 0.3};
    const std::array<double, 2> ys{center[1], center[1] + 1.8};
    const std::array<double, 2> zs{center[2] - 0.3, center[2] + 0.3};
    for (const auto& plane : frustum) {
        bool inside = false;
        for (double z : zs) {
            for (double y : ys) {
                for (double x : xs) {
                    const double side = ((plane[0] * x + plane[1] * y) + plane[2] * z) + plane[3];
                    // The original comparison accepts an unordered corner.
                    inside |= !(side <= 0.0);
                }
            }
        }
        if (!inside) {
            return false;
        }
    }
    return true;
}

}

const std::array<float, 3>& select_player_box_rgb(const PlayerSkeletonRecord& record,
                                                 const std::array<float, 3>& base_rgb,
                                                 const std::array<float, 3>& associated_rgb,
                                                 const std::optional<std::array<float, 3>>& roster_rgb,
                                                 const std::optional<std::array<float, 3>>& teammate_rgb) {
    if (record.roster_match && roster_rgb) {
        return *roster_rgb;
    }
    if (record.teammate && teammate_rgb) {
        return *teammate_rgb;
    }
    return record.associated ? associated_rgb : base_rgb;
}

std::int32_t player_box_range_squared(std::int32_t distance) {
    const auto bits = static_cast<std::uint32_t>(distance);
    const auto squared = bits * bits;
    constexpr auto maximum = std::numeric_limits<std::int32_t>::max();
    if (squared <= static_cast<std::uint32_t>(maximum)) {
        return static_cast<std::int32_t>(squared);
    }
    return static_cast<std::int32_t>(static_cast<std::int64_t>(squared) - 0x1'0000'0000LL);
}

PlayerBoxStyle player_box_style(const PlayerBoxSettings& settings) {
    PlayerBoxStyle style{};
    if (settings.effect_mode == 0) {
        style.composite[0] = {0.25f, 1.f, settings.outline_width, settings.mode == 3};
        style.composite[1] = {1.f, 0.5f, settings.outline_width, true};
        style.composite_count = 2;
    } else if (settings.mode == 3) {
        style.composite[0] = {1.f, 1.f, settings.outline_width, true};
        style.composite_count = 1;
    }
    return style;
}

std::optional<PlayerBox> layout_player_box(const PlayerSkeletonRecord& record,
                                           const Frustum& frustum,
                                           const PlayerBoxSettings& settings) {
    if ((settings.distance_limit && record.scaled_distance_squared > player_box_range_squared(settings.distance_limit)) ||
        (!settings.show_invisible && record.invisible) || (settings.hide_excluded && record.excluded)) {
        return std::nullopt;
    }

    Point center{};
    for (std::size_t axis = 0; axis < center.size(); ++axis) {
        const double previous = record.previous_position[axis];
        center[axis] = (record.position[axis] - previous) + previous;
    }
    if (record.sneaking) {
        center[1] -= 0.125;
    }
    if (!visible(center, frustum)) {
        return std::nullopt;
    }

    const auto& rgb = select_player_box_rgb(record, settings.rgb, settings.associated_rgb,
                                             settings.roster_rgb, settings.teammate_rgb);
    return PlayerBox{
        {
            0.8, 0.0, 0.0, 0.0,
            0.0, 2.0, 0.0, 0.0,
            0.0, 0.0, 0.8, 0.0,
            center[0] - 0.4, center[1], center[2] - 0.4, 1.0,
        },
        {rgb[0], rgb[1], rgb[2], settings.mode == 2 ? 0.25f : 1.f},
    };
}

std::array<float, 4> player_box_gpu_color(const PlayerSkeletonRecord& record,
                                         const std::array<float, 3>& dynamic_rgb,
                                         const PlayerBoxSettings& settings) {
    const auto& rgb = select_player_box_rgb(record, settings.fixed_gpu_rgb ? settings.rgb : dynamic_rgb,
                                             settings.associated_rgb, settings.roster_rgb, settings.teammate_rgb);
    const float divisor = settings.effect_mode == 0 ? 2.f : 1.f;
    return {rgb[0] / divisor, rgb[1] / divisor, rgb[2] / divisor, settings.effect_mode == 0 ? 1.f : 0.5f};
}

}
