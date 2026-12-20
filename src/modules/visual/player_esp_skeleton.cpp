#include "player_esp_skeleton.hpp"

#include <cmath>

namespace opendrip {
namespace {

using Matrix = std::array<double, 16>;
using Point = std::array<double, 3>;
using Frustum = std::array<std::array<float, 4>, 6>;

constexpr double thickness = static_cast<double>(0.01f);
constexpr double degrees_to_radians = 0.017453292519943295;
constexpr double swing_pi = 3.14159265359;

double range_squared(std::int32_t distance) {
    const auto bits = static_cast<std::uint32_t>(distance);
    const auto squared = bits * bits;
    return squared <= 0x7fffffff ? squared : static_cast<double>(squared) - 4294967296.0;
}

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
                    // The original x64 comparison also accepts an unordered corner.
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

void translate(Matrix& matrix, const Point& delta) {
    for (std::size_t row = 0; row < 4; ++row) {
        matrix[12 + row] += (matrix[row] * delta[0] + matrix[4 + row] * delta[1]) +
                            matrix[8 + row] * delta[2];
    }
}

void rotate_x(Matrix& matrix, float angle) {
    const double radians = angle * degrees_to_radians;
    const double cosine = std::cos(radians);
    const double sine = std::sin(radians);
    for (std::size_t row = 0; row < 4; ++row) {
        const double y = matrix[4 + row];
        const double z = matrix[8 + row];
        matrix[4 + row] = y * cosine + z * sine;
        matrix[8 + row] = -y * sine + z * cosine;
    }
}

Matrix box(Matrix matrix, const Point& minimum, const Point& maximum) {
    translate(matrix, minimum);
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const double extent = maximum[axis] - minimum[axis];
        for (std::size_t row = 0; row < 4; ++row) {
            matrix[axis * 4 + row] *= extent;
        }
    }
    return matrix;
}

const std::array<float, 3>& skeleton_rgb(const PlayerSkeletonRecord& record,
                                         const PlayerSkeletonSettings& settings) {
    if (record.roster_match && settings.roster_rgb) {
        return *settings.roster_rgb;
    }
    if (record.teammate && settings.teammate_rgb) {
        return *settings.teammate_rgb;
    }
    return record.associated ? settings.associated_rgb : settings.rgb;
}

}

std::optional<PlayerSkeleton> layout_player_skeleton(const PlayerSkeletonRecord& record,
                                                     const PlayerSkeletonView& view,
                                                     const PlayerSkeletonSettings& settings) {
    if ((settings.distance_limit && record.scaled_distance_squared > range_squared(settings.distance_limit)) ||
        (!settings.show_invisible && record.invisible) || (settings.hide_excluded && record.excluded)) {
        return std::nullopt;
    }

    const float partial = view.partial_tick;
    Point center{};
    for (std::size_t axis = 0; axis < center.size(); ++axis) {
        const double previous = record.previous_position[axis];
        center[axis] = ((record.position[axis] - previous) * partial + previous) - view.origin[axis];
    }
    if (record.sneaking) {
        center[1] -= 0.125;
    }
    if (!visible(center, view.frustum)) {
        return std::nullopt;
    }

    const float yaw = (record.body_yaw - record.previous_body_yaw) * partial + record.previous_body_yaw;
    const double radians = (180.f - yaw) * degrees_to_radians;
    const double cosine = std::cos(radians);
    const double sine = std::sin(radians);
    Matrix pose{
        cosine, 0.0, -sine, 0.0,
        0.0, 1.0, 0.0, 0.0,
        sine, 0.0, cosine, 0.0,
        center[0], center[1], center[2], 1.0,
    };
    const float walk = record.walk_position - (1.f - partial) * record.walk_speed;
    const float speed = (record.walk_speed - record.previous_walk_speed) * partial + record.previous_walk_speed;
    const double phase = static_cast<double>(walk) * 0.6662 + swing_pi;
    const float swing = static_cast<float>((std::cos(phase) * speed) * 180.0 / swing_pi);
    const Point limb_min{-thickness, thickness, -thickness};
    const Point arm_max{thickness, -0.4, thickness};
    const Point leg_max{thickness, -0.6, thickness};

    PlayerSkeleton result{};
    const auto& rgb = skeleton_rgb(record, settings);
    result.color = {rgb[0], rgb[1], rgb[2], 1.f};
    result.parts[0] = box(pose, {-thickness, 0.8, -thickness}, {thickness, 1.52, thickness});
    result.parts[1] = box(pose, {-0.35, 1.2900000002235175, -thickness},
                          {0.35, 1.3099999997764826, thickness});
    result.parts[2] = box(pose, {-0.15, 0.7900000002235175, -thickness},
                          {0.15, 0.8099999997764826, thickness});

    translate(pose, {-0.35, 1.3, 0.0});
    rotate_x(pose, swing);
    result.parts[3] = box(pose, limb_min, arm_max);
    rotate_x(pose, -swing);
    translate(pose, {0.7, 0.0, 0.0});
    rotate_x(pose, -swing);
    result.parts[4] = box(pose, limb_min, arm_max);
    rotate_x(pose, swing);

    translate(pose, {-0.2, -0.5, 0.0});
    rotate_x(pose, -swing);
    result.parts[5] = box(pose, limb_min, leg_max);
    rotate_x(pose, swing);
    translate(pose, {-0.3, 0.0, 0.0});
    rotate_x(pose, swing);
    result.parts[6] = box(pose, limb_min, leg_max);
    return result;
}

}
