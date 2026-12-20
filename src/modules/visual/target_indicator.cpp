#include "target_indicator.hpp"

#include <cmath>

namespace opendrip {
namespace {

using Position = std::array<double, 3>;
constexpr double pi = 3.141592653589793;

AssociatedMarkerPulse pulse(const AssociatedMarkerInput& input, const Position& position) {
    constexpr double period = 3000.0;
    const auto phase = static_cast<float>(std::fmod(static_cast<double>(input.frame_millis), period) / period);
    const double angle = static_cast<double>(phase) * pi;
    const auto progress = static_cast<float>((std::cos(angle + angle - pi / 2.0) + 1.0) * 0.5);
    const float upper = input.target_height + 0.5f;
    const float height = (1.0f - progress) * upper - progress * 0.5f;
    const float amplitude = std::abs((height + 0.5f) / (upper + 0.5f) - 0.5f) * 2.0f;
    return {
        {static_cast<float>(position[0]), static_cast<float>(position[1] + height),
         static_cast<float>(position[2])},
        amplitude * 0.75f,
        input.target_height * 0.5f > height ? 1 : -1,
        input.rgb
    };
}

AssociatedMarkerBox box(const AssociatedMarkerInput& input, Position position) {
    const auto& pose = input.box;
    if (pose.small_offset) {
        position[1] -= 0.125;
    } else if (pose.nearby_player_offset) {
        const double dx = input.target_position[0] - pose.player_position[0];
        const double dy = input.target_position[1] - pose.player_position[1];
        const double dz = input.target_position[2] - pose.player_position[2];
        if (dx * dx + dy * dy + dz * dz < 100.0) {
            position[1] += 0x1.1a9fcp-2f;
        }
    }
    position[1] += static_cast<double>(pose.eye_height + 1.0f);

    float yaw = pose.yaw;
    float pitch = pose.pitch;
    if (pose.view_rotation_override) {
        yaw = (pose.camera_mode == 2 ? 180.0f : 0.0f) + (*pose.view_rotation_override)[0];
        pitch = (*pose.view_rotation_override)[1];
    }
    if (!input.legacy && pose.camera_mode == 2) {
        pitch = -pitch;
    }

    constexpr double degrees_to_radians = pi / 180.0;
    const double yaw_radians = -static_cast<double>(yaw) * degrees_to_radians;
    const double pitch_radians = static_cast<double>(pitch) * degrees_to_radians;
    const double cy = std::cos(yaw_radians);
    const double sy = std::sin(yaw_radians);
    const double cp = std::cos(pitch_radians);
    const double sp = std::sin(pitch_radians);
    constexpr float legacy_scale = 0x1.b4e81ep-6f;
    const double scale = input.legacy ? -legacy_scale : -0.025f;
    const double depth_scale = input.legacy ? legacy_scale : scale;
    const double offset_y = input.legacy && pose.small_offset ? 0x1.2bfffep+3f : 0.0;
    const double yx = sy * sp * scale;
    const double yy = cp * scale;
    const double yz = cy * sp * scale;
    return {{
        cy * scale, 0.0, -sy * scale, 0.0,
        yx, yy, yz, 0.0,
        sy * cp * depth_scale, -sp * depth_scale, cy * cp * depth_scale, 0.0,
        position[0] + offset_y * yx, position[1] + offset_y * yy, position[2] + offset_y * yz, 1.0
    }, input.rgb};
}

}

AssociatedMarker make_associated_marker(const AssociatedMarkerInput& input) {
    Position position{};
    for (std::size_t axis = 0; axis < position.size(); ++axis) {
        const double previous = input.target_previous_position[axis];
        const double current = input.target_position[axis];
        position[axis] = previous + (current - previous) * input.partial_tick - input.camera_position[axis];
    }
    if (input.mode == 1) {
        return box(input, position);
    }
    return pulse(input, position);
}

}
