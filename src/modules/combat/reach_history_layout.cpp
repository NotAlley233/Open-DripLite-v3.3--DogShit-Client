#include "reach_history_layout.hpp"

#include <cmath>
#include <cstddef>

namespace opendrip {
namespace {

using Matrix = std::array<double, 16>;

void translate(Matrix& model, const ReachHistoryPoint& translation) {
    for (std::size_t row = 0; row < 4; ++row) {
        model[12 + row] = ((translation[0] * model[row] + translation[1] * model[4 + row]) +
                            translation[2] * model[8 + row]) + model[12 + row];
    }
}

double length(const ReachHistoryPoint& offset) {
    return std::sqrt((offset[0] * offset[0] + offset[1] * offset[1]) + offset[2] * offset[2]);
}

Matrix segment_box(Matrix model, const ReachHistoryPoint& offset) {
    constexpr float width = 0.05f;
    constexpr float degrees_per_radian = 57.2957763671875f;
    constexpr double radians_per_degree = 0.017453292519943295;
    const double distance = length(offset);
    const double inverse_distance = 1.0 / distance;
    const double dx = offset[0] * inverse_distance;
    const double dy = offset[1] * inverse_distance;
    const double dz = inverse_distance * offset[2];
    const float degrees = static_cast<float>(std::acos((dx * 0.0 + dy * 0.0) + dz)) * degrees_per_radian;
    const double zero_z = dz * 0.0;
    const ReachHistoryPoint axis{
        static_cast<float>(zero_z - dy),
        static_cast<float>(dx - zero_z),
        static_cast<float>(dy * 0.0 + dx * -0.0),
    };
    // Rotation normalizes the cross product even for a segment parallel to Z.
    const double inverse_axis_length = 1.0 / length(axis);
    const double x = axis[0] * inverse_axis_length;
    const double y = axis[1] * inverse_axis_length;
    const double z = inverse_axis_length * axis[2];
    const double angle = degrees * radians_per_degree;
    const double cosine = std::cos(angle);
    const double sine = std::sin(angle);
    const double one_minus_cosine = 1.0 - cosine;
    const double xc = x * one_minus_cosine;
    const double yc = y * one_minus_cosine;
    const double zc = z * one_minus_cosine;
    const double xs = x * sine;
    const double ys = y * sine;
    const double zs = z * sine;
    const std::array<ReachHistoryPoint, 3> rotation{{
        {xc * x + cosine, xc * y + zs, xc * z - ys},
        {yc * x - zs, yc * y + cosine, yc * z + xs},
        {x * zc + ys, y * zc - xs, zc * z + cosine},
    }};
    const ReachHistoryPoint scales{width, width, static_cast<float>(distance)};
    for (std::size_t column = 0; column < 3; ++column) {
        const auto& values = rotation[column];
        for (std::size_t row = 0; row < 4; ++row) {
            model[4 * column + row] = ((values[0] * (row == 0) + values[1] * (row == 1)) +
                                       values[2] * (row == 2)) * scales[column];
        }
    }
    // The original box is centered on the local origin with corners at ±0.5.
    translate(model, {-0.5, -0.5, -0.5});
    return model;
}

}

std::vector<std::array<double, 16>> layout_reach_history(const std::vector<ReachHistoryPoint>& history,
                                                        const ReachHistoryPoint& origin, float body_height) {
    if (history.size() < 2) {
        return {};
    }

    Matrix base{
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1,
    };
    translate(base, {0.0, body_height * 0.5f, 0.0});

    std::vector<Matrix> boxes;
    boxes.reserve(history.size() - 1);
    auto previous = history.front();
    for (std::size_t index = 1; index < history.size(); ++index) {
        const auto& current = history[index];
        if (current == previous) {
            continue;
        }
        const ReachHistoryPoint offset{
            current[0] - previous[0], current[1] - previous[1], current[2] - previous[2],
        };
        auto model = base;
        translate(model, {
            (previous[0] + current[0]) * 0.5 - origin[0],
            (previous[1] + current[1]) * 0.5 - origin[1],
            (previous[2] + current[2]) * 0.5 - origin[2],
        });
        boxes.push_back(segment_box(model, offset));
        previous = current;
    }
    return boxes;
}

}
