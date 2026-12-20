#include "trajectories_replay.hpp"

#include <cmath>

namespace opendrip {
namespace {

void update_marker(TrajectoryHit& hit, const TrajectoryPosition& from, const TrajectoryPosition& to,
                   float partial_tick, const TrajectoryReplayQueries& queries) {
    if (hit.block && hit.position != trajectory_missing_hit) {
        if (queries.block_position) {
            const auto position = queries.block_position(queries.context, from, to);
            if (position) {
                hit.position = *position;
            }
        }
    } else if (queries.entity_position && hit.entity_id != -1 && hit.entity_position &&
               *hit.entity_position != trajectory_missing_hit) {
        const auto position = queries.entity_position(queries.context, hit.entity_id, partial_tick);
        if (position) {
            for (std::size_t axis = 0; axis < position->size(); ++axis) {
                const double delta = (*position)[axis] - (*hit.entity_position)[axis];
                (*hit.entity_position)[axis] += delta;
                if (hit.entity_bounds) {
                    hit.entity_bounds->minimum[axis] += delta;
                    hit.entity_bounds->maximum[axis] += delta;
                }
            }
        }
    }
}

}

TrajectoryPosition trajectory_held_camera_position(const TrajectoryPosition& camera_position, float yaw) {
    const float horizontal = yaw * static_cast<float>(trajectory_radians);
    const double x = static_cast<float>(std::cos(static_cast<double>(horizontal))) * -0.16;
    const double z = static_cast<float>(std::sin(static_cast<double>(horizontal))) * -0.16;
    const double inverse_length = 1.0 / std::sqrt(x * x + z * z);
    return {camera_position[0] + (x * inverse_length) * 0.1,
            camera_position[1] - static_cast<double>(0.1f),
            camera_position[2] + (z * inverse_length) * 0.1};
}

TrajectoryPath replay_held_trajectory(TrajectoryPath& phase2, const TrajectoryPose& pose, float partial_tick,
                                      TrajectoryHeldReplayState& state, const TrajectoryReplayQueries& queries) {
    if (phase2.points.empty()) {
        return {phase2.origin, {}, std::nullopt};
    }

    const auto launch = trajectory_held_launch(pose, state);
    TrajectoryPath result{launch.origin, {}, std::nullopt};
    result.points.reserve(phase2.points.size());
    if (state.charge_ticks != -1) {
        // The redraw consumes cached speed before it stores the fractionally charged speed.
        const float charge_ticks = static_cast<float>(state.charge_ticks) + partial_tick;
        state.speed = static_cast<double>(trajectory_bow_strength(charge_ticks)) * 3.0;
    }

    auto position = launch.origin;
    auto previous = position;
    auto velocity = launch.velocity;
    for (const auto& point : phase2.points) {
        if (point.position == TrajectoryPosition{}) {
            continue;
        }
        previous = position;
        for (std::size_t axis = 0; axis < position.size(); ++axis) {
            position[axis] += velocity[axis];
        }
        result.points.push_back({position, point.drag});

        if (state.physics.accelerated) {
            const auto [x, y, z] = velocity;
            const double inverse_length = 1.0 / std::sqrt((y * y + x * x) + z * z);
            for (auto& axis : velocity) {
                axis += (axis * inverse_length) * 0.1;
            }
        }
        velocity = {velocity[0] * point.drag, velocity[1] * point.drag - state.physics.gravity, velocity[2] * point.drag};
    }

    if (phase2.hit && !result.points.empty()) {
        update_marker(*phase2.hit, previous, position, partial_tick, queries);
        auto hit = *phase2.hit;
        if (hit.block && hit.position == trajectory_missing_hit) {
            hit.block.reset();
        }
        if (!hit.entity_position || *hit.entity_position == trajectory_missing_hit) {
            hit.entity_position.reset();
            hit.entity_bounds.reset();
        }
        result.hit = hit;
    }
    return result;
}

}
