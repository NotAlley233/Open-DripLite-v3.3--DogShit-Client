#pragma once

#include "../../modules/visual/trajectories.hpp"

#include <jni.h>

#include <functional>
#include <optional>

namespace opendrip {

enum class GameVersion;

namespace world_entities {
class EntitySample;
class WorldEntityFrame;
}

std::optional<TrajectoryHeldItem> read_trajectory_item(
    JNIEnv* env, GameVersion version, jclass client_type, world_entities::EntitySample& sample);
std::optional<TrajectoryPose> read_trajectory_pose(JNIEnv* env, GameVersion version, world_entities::EntitySample& player);
std::optional<TrajectoryPose> read_trajectory_draw_pose(
    JNIEnv* env, GameVersion version, world_entities::EntitySample& player, float partial);
std::optional<TrajectoryPosition> read_trajectory_interpolated_position(
    JNIEnv* env, GameVersion version, jobject entity, float partial);
std::optional<TrajectoryPosition> read_trajectory_interpolated_position(
    JNIEnv* env, GameVersion version, jclass entity_type, world_entities::EntitySample& entity, float partial);
bool read_trajectory_projectiles(JNIEnv* env, GameVersion version, jclass client_type,
                                 bool arrows, bool fireballs, bool throwables,
                                 std::vector<TrajectoryProjectile>& out,
                                 world_entities::WorldEntityFrame& frame,
                                 const std::function<bool(int32_t)>& has_cached_path = {});

}
