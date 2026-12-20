#pragma once

#include "trajectories.hpp"

namespace opendrip {

struct TrajectoryReplayQueries {
    void* context = nullptr;
    std::optional<TrajectoryPosition> (*block_position)(void*, const TrajectoryPosition&,
                                                       const TrajectoryPosition&) = nullptr;
    std::optional<TrajectoryPosition> (*entity_position)(void*, int32_t, float) = nullptr;
};

inline constexpr double trajectory_radians = 0.017453292519943295;

float trajectory_bow_strength(float charge_ticks);
TrajectoryLaunch trajectory_held_launch(const TrajectoryPose& pose, const TrajectoryHeldReplayState& state);
TrajectoryPosition trajectory_held_camera_position(const TrajectoryPosition& camera_position, float yaw);
TrajectoryPath replay_held_trajectory(TrajectoryPath& phase2, const TrajectoryPose& pose, float partial_tick,
                                      TrajectoryHeldReplayState& state, const TrajectoryReplayQueries& queries = {});

}
