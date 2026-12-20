#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <variant>

namespace opendrip {

struct AssociatedMarkerPulse {
    std::array<float, 3> center;
    float height;
    int direction;
    std::array<float, 3> rgb;
};

struct AssociatedMarkerBox {
    // Column-major model matrix with camera-relative translation.
    std::array<double, 16> model;
    std::array<float, 3> rgb;
};

using AssociatedMarker = std::variant<AssociatedMarkerPulse, AssociatedMarkerBox>;

struct AssociatedMarkerBoxPose {
    float eye_height = 0.f;
    float yaw = 0.f;
    float pitch = 0.f;
    int camera_mode = 0;
    bool small_offset = false;
    bool nearby_player_offset = false;
    std::array<double, 3> player_position{};
    std::optional<std::array<float, 2>> view_rotation_override;
};

struct AssociatedMarkerInput {
    std::array<double, 3> target_previous_position{};
    std::array<double, 3> target_position{};
    std::array<double, 3> camera_position{};
    std::array<float, 3> rgb{};
    float partial_tick = 0.f;
    std::uint64_t frame_millis = 0;
    float target_height = 0.f;
    int mode = 0;
    bool legacy = false;
    AssociatedMarkerBoxPose box;
};

AssociatedMarker make_associated_marker(const AssociatedMarkerInput& input);

}
