#include "trajectories_replay.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {
namespace {

struct HeldProfile {
    int32_t legacy_id, modern_id;
    double speed, pitch_offset, direction_scale;
    TrajectoryPhysics physics;
};

constexpr HeldProfile splash{-1, -1, 0.5, -20.0, 0.4, {0.05, 0.99, 0.6, 0.25, false}};
constexpr HeldProfile held_profiles[]{
    {261, 832, 3.0, 0.0, 1.0, {0.05, 0.99, 0.6, 0.5, false}},
    {332, 945, 1.5, 0.0, 0.4, {0.03, 0.99, 0.6, 0.25, false}},
    {344, 960, 1.5, 0.0, 0.4, {0.03, 0.99, 0.6, 0.25, false}},
    {368, 1042, 1.5, 0.0, 0.4, {0.03, 0.99, 0.6, 0.25, false}},
    {384, 1138, static_cast<double>(0.7f), -20.0, 0.4, {0.07, 0.99, 0.6, 0.25, false}},
    {346, 980, 1.5, 0.0, 1.0, {0.04, 0.92, 0.6, 0.5, false}},
    {-1, 1243, 3.0, 0.0, 1.0, {0.05, 0.99, 0.6, 0.5, false}},
    {-1, 1240, 2.5, 0.0, 1.0, {0.05, 0.99, 0.99, 0.5, false}},
    {385, 1139, 1.5, 0.0, 1.0, {0.0, 0.95, 0.8, 1.0, true}},
};

const HeldProfile* held_profile(const TrajectoryHeldItem& item, bool modern) {
    if (item.id >= 0) {
        for (const auto& profile : held_profiles) {
            if (item.id == (modern ? profile.modern_id : profile.legacy_id)) {
                return &profile;
            }
        }
    }
    return item.splash ? &splash : nullptr;
}

bool finite(const TrajectoryPosition& position) {
    return std::all_of(position.begin(), position.end(), [](double value) { return std::isfinite(value); });
}

double length(const TrajectoryPosition& direction) {
    const auto [x, y, z] = direction;
    return std::sqrt(x * x + y * y + z * z);
}

}

float trajectory_bow_strength(float charge_ticks) {
    const float charge = charge_ticks / 20.0f;
    return std::min((charge * charge + (charge + charge)) / 3.0f, 1.0f);
}

TrajectoryLaunch trajectory_held_launch(const TrajectoryPose& pose, const TrajectoryHeldReplayState& state) {
    const float horizontal = pose.yaw * static_cast<float>(trajectory_radians);
    const float vertical = pose.pitch * static_cast<float>(trajectory_radians);
    const float sin_yaw = static_cast<float>(std::sin(static_cast<double>(horizontal)));
    const float cos_yaw = static_cast<float>(std::cos(static_cast<double>(horizontal)));
    const float cos_pitch = static_cast<float>(std::cos(static_cast<double>(vertical)));
    const TrajectoryPosition origin{
        pose.position[0] - static_cast<double>(cos_yaw * 0.16f),
        (pose.position[1] + pose.eye_height) - static_cast<double>(0.1f),
        pose.position[2] - static_cast<double>(sin_yaw * 0.16f),
    };
    TrajectoryPosition direction{
        static_cast<double>(-sin_yaw * cos_pitch) * state.direction_scale,
        -std::sin((state.pitch_offset + pose.pitch) * trajectory_radians) * state.direction_scale,
        static_cast<double>(cos_yaw * cos_pitch) * state.direction_scale,
    };
    const double inverse_length = 1.0 / length(direction);
    for (auto& axis : direction) {
        axis = (axis * inverse_length) * state.speed;
    }
    return {origin, direction, state.physics};
}

std::optional<TrajectoryLaunch> launch_held_trajectory(const TrajectoryHeldItem& item, const TrajectoryPose& pose,
                                                      bool modern, bool preview_bow,
                                                      TrajectoryHeldReplayState* replay) {
    const auto* profile = held_profile(item, modern);
    if (!profile || !finite(pose.position) || !std::isfinite(pose.yaw) || !std::isfinite(pose.pitch) ||
        !std::isfinite(pose.eye_height)) {
        return std::nullopt;
    }

    TrajectoryHeldReplayState state{profile->speed, profile->pitch_offset, profile->direction_scale, profile->physics};
    if (profile == &held_profiles[0]) {
        if (item.remaining) {
            // The subtraction in the predictor uses a 32-bit register.
            const auto elapsed = uint32_t{72000} - static_cast<uint32_t>(item.remaining);
            state.charge_ticks = static_cast<int32_t>(elapsed);
            state.bow_strength = trajectory_bow_strength(static_cast<float>(state.charge_ticks));
            state.speed = static_cast<double>(state.bow_strength) * 3.0;
        } else if (!preview_bow) {
            return std::nullopt;
        }
    }
    if (replay) {
        *replay = state;
    }
    return trajectory_held_launch(pose, state);
}

TrajectoryLaunch launch_flying_trajectory(const TrajectoryProjectile& projectile) {
    TrajectoryPhysics physics{0.03, 0.99, 0.6, 0.25, false};
    switch (projectile.kind) {
        case TrajectoryProjectileKind::arrow:
            physics = {0.05, 0.99, 0.6, 0.3, false};
            break;
        case TrajectoryProjectileKind::fireball:
            physics = {0.0, 0.95, 0.8, 1.0, true};
            break;
        case TrajectoryProjectileKind::throwable:
            break;
    }
    return {projectile.position, projectile.velocity, physics};
}

TrajectoryPath trace_trajectory(const TrajectoryLaunch& launch, const TrajectoryQueries& queries,
                                std::size_t step_limit) {
    TrajectoryPath result{launch.origin, {}, {}};
    step_limit = std::min(step_limit, trajectory_step_limit);
    result.points.reserve(step_limit);
    auto position = launch.origin;
    auto velocity = launch.velocity;
    const auto& physics = launch.physics;
    float drag = static_cast<float>(physics.air_drag);
    for (std::size_t step = 0; step < step_limit; ++step) {
        const TrajectoryPosition end{position[0] + velocity[0], position[1] + velocity[1], position[2] + velocity[2]};
        if (!finite(position) || !finite(end)) {
            break;
        }
        if (queries.hit) {
            result.hit = queries.hit(queries.context, position, end, physics.diameter);
            if (result.hit) {
                result.points.push_back({result.hit->position, drag});
                break;
            }
        }

        result.points.push_back({end, drag});
        if (physics.accelerated) {
            const double inverse_length = 1.0 / length(velocity);
            for (auto& axis : velocity) {
                axis += axis * inverse_length * 0.1;
            }
        }
        velocity = {velocity[0] * drag, velocity[1] * drag - physics.gravity, velocity[2] * drag};
        position = end;
        const bool in_water = queries.water && queries.water(queries.context, end);
        drag = static_cast<float>(in_water ? physics.water_drag : physics.air_drag);
    }
    return result;
}

}
