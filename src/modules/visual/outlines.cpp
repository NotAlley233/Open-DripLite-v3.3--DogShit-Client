#include "outlines.hpp"

#include "player_esp_boxes.hpp"
#include "player_esp_skeleton.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {
namespace {

using Matrix = std::array<double, 16>;
using Point = std::array<double, 3>;

constexpr float pi = 3.1415927f;
constexpr float radians_to_degrees = 57.295776f;
constexpr double degrees_to_radians = 0.017453292519943295;

float interpolate(float current, float previous, float partial) {
    return (current - previous) * partial + previous;
}

float sine(float radians) {
    return static_cast<float>(std::sin(static_cast<double>(radians)));
}

float cosine(float radians) {
    return static_cast<float>(std::cos(static_cast<double>(radians)));
}

bool visible(const Point& center, const PlayerSkeletonView& view) {
    const std::array<double, 2> xs{center[0] - 0.3, center[0] + 0.3};
    const std::array<double, 2> ys{center[1], center[1] + 1.8};
    const std::array<double, 2> zs{center[2] - 0.3, center[2] + 0.3};
    for (const auto& plane : view.frustum) {
        bool inside = false;
        for (double z : zs) {
            for (double y : ys) {
                for (double x : xs) {
                    const double side = ((plane[0] * x + plane[1] * y) + plane[2] * z) + plane[3];
                    // The native comparison accepts an unordered corner.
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

void scale(Matrix& matrix, const Point& extent) {
    for (std::size_t axis = 0; axis < extent.size(); ++axis) {
        for (std::size_t row = 0; row < 4; ++row) {
            matrix[axis * 4 + row] *= extent[axis];
        }
    }
}

void rotate(Matrix& matrix, float degrees, const Point& axis) {
    const double radians = degrees * degrees_to_radians;
    const double c = std::cos(radians);
    const double s = std::sin(radians);
    auto [x, y, z] = axis;
    const double inverse_length = 1.0 / std::sqrt((x * x + y * y) + z * z);
    x *= inverse_length;
    y *= inverse_length;
    z *= inverse_length;
    const auto cx = x * (1.0 - c);
    const auto cy = y * (1.0 - c);
    const auto cz = z * (1.0 - c);
    const std::array<Point, 3> columns{{
        {cx * x + c, cx * y + z * s, cx * z - y * s},
        {cy * x - z * s, cy * y + c, cy * z + x * s},
        {cz * x + y * s, cz * y - x * s, cz * z + c},
    }};
    const Matrix prior = matrix;
    for (std::size_t column = 0; column < columns.size(); ++column) {
        const auto [a, b, d] = columns[column];
        for (std::size_t row = 0; row < 4; ++row) {
            matrix[column * 4 + row] = (prior[row] * a + prior[4 + row] * b) + prior[8 + row] * d;
        }
    }
}

constexpr Point pitch_axis{1.0, 0.0, 0.0};
constexpr Point yaw_axis{0.0, 1.0, 0.0};
constexpr Point roll_axis{0.0, 0.0, 1.0};
constexpr Point swing_axis{0.0, 1.0, 1.0};

void rotate_pose(Matrix& matrix, float radians, const Point& axis) {
    if (radians != 0.f) {
        rotate(matrix, radians * radians_to_degrees, axis);
    }
}

Matrix box(Matrix pose, const Point& minimum, const Point& extent) {
    translate(pose, minimum);
    scale(pose, extent);
    return pose;
}

const std::array<float, 3>& model_rgb(const PlayerSkeletonRecord& record,
                                     const PlayerModelSettings& settings) {
    if (record.roster_match && settings.roster_rgb) {
        return *settings.roster_rgb;
    }
    if (record.teammate && settings.teammate_rgb) {
        return *settings.teammate_rgb;
    }
    if (record.associated) {
        return settings.associated_rgb;
    }
    return settings.fixed_rgb ? settings.rgb : record.dynamic_rgb;
}

float arm_pitch(float gait_cosine, float speed, bool holding) {
    const float pitch = ((gait_cosine + gait_cosine) * speed) * 0.5f;
    return holding ? pitch * 0.5f - 0.31415927f : pitch;
}

Matrix arm_box(Matrix pose, const Point& pivot, float roll, float yaw, float pitch, double minimum_x) {
    translate(pose, pivot);
    rotate_pose(pose, roll, roll_axis);
    rotate_pose(pose, yaw, swing_axis);
    rotate_pose(pose, pitch, pitch_axis);
    return box(pose, {minimum_x, -0.140625, -0.140625}, {0.265625, 0.765625, 0.265625});
}

Matrix leg_box(Matrix pose, const Point& pivot, float pitch) {
    translate(pose, pivot);
    rotate(pose, pitch * radians_to_degrees, pitch_axis);
    return box(pose, {-0.140625, 0.015625, -0.140625}, {0.265625, 0.765625, 0.265625});
}

}

std::array<float, 4> player_model_gpu_color(const PlayerSkeletonRecord& record,
                                           const PlayerModelSettings& settings) {
    const auto& rgb = model_rgb(record, settings);
    return {rgb[0] * 0.5f, rgb[1] * 0.5f, rgb[2] * 0.5f, 1.f};
}

std::optional<PlayerModel> layout_player_model(const PlayerSkeletonRecord& record,
                                               const PlayerSkeletonView& view,
                                               const PlayerModelSettings& settings) {
    if ((settings.distance_limit && record.scaled_distance_squared > player_box_range_squared(settings.distance_limit)) ||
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
    if (!visible(center, view)) {
        return std::nullopt;
    }

    const float body_yaw = interpolate(record.body_yaw, record.previous_body_yaw, partial);
    Matrix base{
        1.0, 0.0, 0.0, 0.0,
        0.0, 1.0, 0.0, 0.0,
        0.0, 0.0, 1.0, 0.0,
        center[0], center[1], center[2], 1.0,
    };
    rotate(base, 180.f - body_yaw, yaw_axis);
    scale(base, {-1.0, -1.0, 1.0});
    scale(base, {0.9375, 0.9375, 0.9375});
    translate(base, {0.0, -1.5078125, 0.0});
    if (record.sneaking) {
        translate(base, {0.0, 0.2f, 0.0});
    }

    // The shared record supplies the entity attack/swing animation endpoints.
    float phase_delta = record.swing_progress - record.previous_swing_progress;
    if (phase_delta < 0.f) {
        phase_delta = 1.f + phase_delta;
    }
    const float phase = phase_delta * partial + record.previous_swing_progress;
    const float yaw = interpolate(record.yaw, record.previous_yaw, partial) - body_yaw;
    const float pitch = interpolate(record.pitch, record.previous_pitch, partial);
    const float age = static_cast<float>(record.ticks_existed) + partial;
    const float idle_roll = cosine(age * 0.09f) * 0.05f + 0.05f;
    const float idle_pitch = sine(age * 0.067f) * 0.05f;
    const float gait = (record.walk_position - record.walk_speed * (1.f - partial)) * 0.6662f;
    const float speed = std::min(interpolate(record.walk_speed, record.previous_walk_speed, partial), 1.f);
    const float gait_cosine = cosine(gait);
    const float opposite_gait_cosine = cosine(pi + gait);

    PlayerModel result{};
    const auto& rgb = model_rgb(record, settings);
    result.color = {rgb[0], rgb[1], rgb[2], 1.f};

    Matrix head = base;
    translate(head, {0.0, record.sneaking ? 0.0625 : 0.0, 0.0});
    rotate(head, yaw, yaw_axis);
    rotate(head, pitch, pitch_axis);
    result.parts[0] = box(head, {-0.28125, -0.53125, -0.28125}, {0.5625, 0.5625, 0.5625});

    Matrix torso = base;
    const float root_phase = std::sqrt(phase) * pi;
    const float torso_swing = phase > -9990.f ? sine(root_phase + root_phase) * 0.2f : 0.f;
    rotate_pose(torso, torso_swing, swing_axis);
    rotate_pose(torso, record.sneaking ? 0.5f : 0.f, pitch_axis);
    result.parts[1] = box(torso, {-0.25, -0.0, -0.125}, {0.5, 0.75, 0.25});

    float right_pitch = arm_pitch(opposite_gait_cosine, speed, record.right_hand_holding_item);
    float left_pitch = arm_pitch(gait_cosine, speed, record.left_hand_holding_item);
    float right_roll = idle_roll;
    float right_yaw = 0.f;
    float left_yaw = 0.f;
    Point right_pivot{-0.3125, 0.125, 0.0};
    Point left_pivot{0.3125, 0.125, 0.0};
    if (phase > 0.f) {
        const float swing_cosine = cosine(torso_swing);
        const float swing_sine = sine(torso_swing);
        right_pivot = {(-5.f * swing_cosine) * 0.0625f, 0.125, (5.f * swing_sine) * 0.0625f};
        left_pivot = {(5.f * swing_cosine) * 0.0625f, 0.125, (-5.f * swing_sine) * 0.0625f};
        const float phase_sine = sine(phase * pi);
        const float remaining = 1.f - phase;
        const float remaining_squared = remaining * remaining;
        const float eased = 1.f - remaining_squared * remaining_squared;
        const float pitch_response = ((pitch / radians_to_degrees - 0.7f) * phase_sine) * -0.75f;
        right_pitch = static_cast<float>(right_pitch - (sine(eased * pi) * 1.2 + pitch_response));
        left_pitch += torso_swing;
        right_roll += phase_sine * -0.4f;
        right_yaw = torso_swing * 2.f + torso_swing;
        left_yaw = torso_swing;
    }
    if (record.sneaking) {
        right_pitch += 0.4f;
        left_pitch += 0.4f;
    }
    result.parts[2] = arm_box(base, right_pivot, right_roll, right_yaw, right_pitch + idle_pitch, -0.203125);
    result.parts[3] = arm_box(base, left_pivot, -idle_roll, left_yaw, left_pitch - idle_pitch, -0.078125);

    const double leg_y = record.sneaking ? 0.5625 : 0.75;
    result.parts[4] = leg_box(base, {-0.11875f, leg_y, record.sneaking ? 0.25 : 0.0},
                              (gait_cosine * 1.4f) * speed);
    result.parts[5] = leg_box(base, {0.11875f, leg_y, record.sneaking ? 0.25f : 0.00625f},
                              (opposite_gait_cosine * 1.4f) * speed);
    return result;
}

}
