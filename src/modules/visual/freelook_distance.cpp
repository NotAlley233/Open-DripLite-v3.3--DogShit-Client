#include "freelook_distance.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace opendrip {
namespace {

constexpr int32_t wheel_delta_per_step = 120;
constexpr double legacy_camera_distance = 4.0;

float wheel_distance(int32_t steps) noexcept {
    return static_cast<float>(steps) * 0.5f;
}

template <typename Number>
Number adjust_distance(Number base, uint32_t& stored_steps) noexcept {
    if (stored_steps == 0) {
        return base;
    }
    constexpr auto minimum = (std::numeric_limits<int32_t>::min)();
    constexpr auto maximum = (std::numeric_limits<int32_t>::max)();
    constexpr int64_t modulus = int64_t{1} << 32;
    int32_t steps = static_cast<int32_t>(stored_steps <= maximum ? stored_steps : stored_steps - modulus);
    const Number upper = base - Number{0.5};
    const Number lower = -5 * base;
    // Find the same integer boundaries as the sample's decrement/increment loops,
    // including the rounding of the signed step count to float.
    if (wheel_distance(steps) > upper) {
        int32_t first = minimum;
        int32_t last = steps;
        while (first < last) {
            const auto middle = static_cast<int32_t>(first + (static_cast<int64_t>(last) - first + 1) / 2);
            if (wheel_distance(middle) > upper) {
                last = middle - 1;
            } else {
                first = middle;
            }
        }
        steps = first;
    }
    if (wheel_distance(steps) < lower) {
        int32_t first = steps;
        int32_t last = maximum;
        while (first < last) {
            const auto middle = static_cast<int32_t>(first + (static_cast<int64_t>(last) - first) / 2);
            if (wheel_distance(middle) < lower) {
                first = middle + 1;
            } else {
                last = middle;
            }
        }
        steps = first;
    }
    stored_steps = static_cast<uint32_t>(steps);
    return base - wheel_distance(steps);
}

double obstruction_distance(const ViewPosition& eye, ViewRotation rotation, double distance, ViewRayQuery query) {
    if (!query.hit) {
        return distance;
    }
    constexpr float pi = 0x1.921fb6p+1f;
    const float yaw = rotation.yaw / 180.0f * pi;
    const float pitch = rotation.pitch / 180.0f * pi;
    const double pitch_cosine = static_cast<float>(std::cos(static_cast<double>(pitch)));
    const double pitch_sine = static_cast<float>(std::sin(static_cast<double>(pitch)));
    const double yaw_cosine = static_cast<float>(std::cos(static_cast<double>(yaw)));
    const double yaw_sine = static_cast<float>(std::sin(static_cast<double>(yaw)));
    const ViewPosition camera{
        yaw_sine * pitch_cosine * distance + eye[0],
        pitch_sine * distance + eye[1],
        eye[2] - yaw_cosine * pitch_cosine * distance,
    };
    for (int corner = 0; corner < 8; ++corner) {
        const double x = corner & 1 ? 0.1f : -0.1f;
        const double y = corner & 2 ? 0.1f : -0.1f;
        const double z = corner & 4 ? 0.1f : -0.1f;
        const ViewPosition start{eye[0] + x, eye[1] + y, eye[2] + z};
        const ViewPosition end{x + camera[0] + z, y + camera[1], z + camera[2]};
        if (const auto hit = query.hit(query.context, start, end)) {
            const double dx = eye[0] - (*hit)[0];
            const double dy = eye[1] - (*hit)[1];
            const double dz = eye[2] - (*hit)[2];
            // Legacy Vec3.distanceTo narrows Math.sqrt's result before returning double.
            const double hit_distance = static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz));
            distance = (std::min)(distance, hit_distance);
        }
    }
    return distance;
}

}

bool ViewOverrideDistance::add_wheel(int32_t delta, bool enabled) noexcept {
    if (!enabled || (delta > -wheel_delta_per_step && delta < wheel_delta_per_step)) {
        return false;
    }
    wheel_steps_ += static_cast<uint32_t>(delta / wheel_delta_per_step);
    return true;
}

ViewDistances ViewOverrideDistance::sample(const ViewPosition& eye, ViewRotation physical, ViewRotation display,
                                           float multiplier, bool bypass_display_collision, ViewRayQuery query) {
    const double bypass_distance = bypass_display_collision
        ? adjust_distance(4.0f * multiplier, wheel_steps_) : 0.0;
    const double physical_distance = obstruction_distance(eye, physical, legacy_camera_distance, query);
    const double display_distance = bypass_display_collision ? bypass_distance : obstruction_distance(
        eye, display, adjust_distance(legacy_camera_distance * multiplier, wheel_steps_), query);
    return {physical_distance, display_distance};
}

}
