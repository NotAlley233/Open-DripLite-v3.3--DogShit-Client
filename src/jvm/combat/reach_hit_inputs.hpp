#pragma once

#include <jni.h>

namespace opendrip {

enum class GameVersion;
class ReachHistory;
class ReachHitState;
struct ReachHitPolicy;

namespace world_entities {
class WorldEntityFrame;
}

bool update_reach_host_hit(JNIEnv* env, GameVersion version, jclass client_type, jobject client, jobject local,
                           world_entities::WorldEntityFrame& entities, const ReachHitPolicy& policy,
                           float sampled_range, const ReachHistory* history, ReachHitState& state);

}
