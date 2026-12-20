#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace opendrip {

using TrajectoryPosition = std::array<double, 3>;
inline constexpr TrajectoryPosition trajectory_missing_hit{-1.0, -1.0, -1.0};

struct TrajectoryHeldItem {
    int32_t id;
    bool splash;
    int32_t remaining;
};

enum class TrajectoryProjectileKind { arrow, fireball, throwable };

struct TrajectoryProjectile {
    int32_t id;
    TrajectoryProjectileKind kind;
    TrajectoryPosition position, velocity;
    bool eligible = true;
    bool cache_ineligible = true;
};

struct TrajectoryPose {
    TrajectoryPosition position;
    float yaw;
    float pitch;
    float eye_height;
};

struct TrajectoryBounds {
    TrajectoryPosition minimum, maximum;
};

struct TrajectoryBlockHit {
    std::array<int32_t, 3> cell;
    TrajectoryPosition normal;
};

struct TrajectoryHit {
    TrajectoryPosition position;
    int32_t entity_id = -1;
    std::optional<TrajectoryBlockHit> block;
    std::optional<TrajectoryBounds> entity_bounds;
    std::optional<TrajectoryPosition> entity_position = std::nullopt;
};

struct TrajectoryPhysics {
    double gravity;
    double air_drag;
    double water_drag;
    double diameter;
    bool accelerated;
};

struct TrajectoryLaunch {
    TrajectoryPosition origin, velocity;
    TrajectoryPhysics physics;
};

struct TrajectoryHeldReplayState {
    double speed;
    double pitch_offset;
    double direction_scale;
    TrajectoryPhysics physics;
    int32_t charge_ticks = -1;
    float bow_strength = -1.0f;
};

struct TrajectoryQueries {
    void* context;
    std::optional<TrajectoryHit> (*hit)(void*, const TrajectoryPosition&, const TrajectoryPosition&, double diameter);
    bool (*water)(void*, const TrajectoryPosition&);
};

struct TrajectoryPoint {
    TrajectoryPosition position;
    double drag;
};

struct TrajectoryPath {
    TrajectoryPosition origin;
    std::vector<TrajectoryPoint> points;
    std::optional<TrajectoryHit> hit;
};

struct TrajectoryFlightPath {
    TrajectoryPath path;
    std::array<float, 3> rgb;
    int32_t expiry_tick;
    bool valid;
    std::size_t age = 0;
};

inline constexpr std::size_t trajectory_step_limit = 100;

std::optional<TrajectoryLaunch> launch_held_trajectory(const TrajectoryHeldItem& item, const TrajectoryPose& pose,
                                                      bool modern, bool preview_bow,
                                                      TrajectoryHeldReplayState* replay = nullptr);
TrajectoryLaunch launch_flying_trajectory(const TrajectoryProjectile& projectile);
TrajectoryPath trace_trajectory(const TrajectoryLaunch& launch, const TrajectoryQueries& queries,
                                std::size_t step_limit = trajectory_step_limit);

}
