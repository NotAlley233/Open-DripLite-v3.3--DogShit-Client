#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace opendrip {

struct PlayerHealth {
    float current;
    float maximum;
    float absorption;
};

struct PlayerSkeletonRecord {
    std::array<double, 3> position{};
    std::array<double, 3> previous_position{};
    double scaled_distance_squared = 0.0;
    float body_yaw = 0.f;
    float previous_body_yaw = 0.f;
    float walk_position = 0.f;
    float walk_speed = 0.f;
    float previous_walk_speed = 0.f;
    bool sneaking = false;
    bool excluded = false;
    bool teammate = false;
    bool roster_match = false;
    bool associated = false;
    bool invisible = false;
    float pitch = 0.f;
    float previous_pitch = 0.f;
    float yaw = 0.f;
    float previous_yaw = 0.f;
    std::int32_t ticks_existed = 0;
    bool left_hand_holding_item = false;
    bool right_hand_holding_item = false;
    bool aiming_bow = false;
    std::array<float, 3> dynamic_rgb{};
    float swing_progress = 0.f;
    float previous_swing_progress = 0.f;
    double distance_squared = 0.0;
    float height = 0.f;
    std::optional<PlayerHealth> health;
};

struct PlayerSkeletonView {
    std::array<double, 3> origin{};
    float partial_tick = 0.f;
    std::array<std::array<float, 4>, 6> frustum{};
};

enum class PlayerSkeletonGpuColor { dynamic, fixed, overrides_only };

struct PlayerSkeletonSettings {
    std::int32_t distance_limit = 0;
    bool show_invisible = false;
    bool hide_excluded = false;
    std::array<float, 3> rgb{};
    std::array<float, 3> associated_rgb{};
    std::optional<std::array<float, 3>> roster_rgb;
    std::optional<std::array<float, 3>> teammate_rgb;
    std::array<float, 3> gpu_rgb{};
    PlayerSkeletonGpuColor gpu_color = PlayerSkeletonGpuColor::dynamic;
};

struct PlayerSkeleton {
    // Each column-major matrix maps a unit cube [0, 1] into camera-relative space.
    std::array<std::array<double, 16>, 7> parts;
    std::array<float, 4> color;
};

std::optional<PlayerSkeleton> layout_player_skeleton(const PlayerSkeletonRecord& record,
                                                     const PlayerSkeletonView& view,
                                                     const PlayerSkeletonSettings& settings);

}
