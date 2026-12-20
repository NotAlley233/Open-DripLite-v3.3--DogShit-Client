#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace opendrip {

using WorldFrustum = std::array<std::array<float, 4>, 6>;

inline WorldFrustum world_frustum(const std::array<double, 16>& model_view,
                                 const std::array<double, 16>& projection) {
    std::array<float, 16> clip{};
    for (std::size_t col = 0; col < 4; ++col) {
        for (std::size_t row = 0; row < 4; ++row) {
            for (std::size_t axis = 0; axis < 4; ++axis) {
                clip[col * 4 + row] += static_cast<float>(projection[axis * 4 + row]) *
                                       static_cast<float>(model_view[col * 4 + axis]);
            }
        }
    }

    // The renderer stores planes right, left, bottom, top, far and near.
    constexpr std::array<int, 6> signs{-1, 1, 1, -1, -1, 1};
    WorldFrustum planes{};
    for (std::size_t index = 0; index < planes.size(); ++index) {
        auto& plane = planes[index];
        for (std::size_t col = 0; col < plane.size(); ++col) {
            const float face = clip[col * 4 + index / 2];
            const float w = clip[col * 4 + 3];
            plane[col] = signs[index] > 0 ? w + face : w - face;
        }
        const float length = std::sqrt(plane[0] * plane[0] + plane[1] * plane[1] + plane[2] * plane[2]);
        for (float& component : plane) {
            component /= length;
        }
    }
    return planes;
}

}
