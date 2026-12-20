#pragma once

#include "../../modules/combat/reach_history.hpp"

#include <jni.h>
#include <opendrip/jvm.h>

namespace opendrip {

enum class GameVersion;
class HudPlayerExclusions;
class HudRadarRoster;

namespace world_entities {
class WorldEntityFrame;
}

bool read_reach_history_sample(JNIEnv* env, GameVersion version, jclass client_type, jobject local,
                               world_entities::WorldEntityFrame& entities, const OpenDripJvmReachHistoryV1& settings,
                               const OpenDripJvmHudRadarPolicyV1& radar_policy, const HudRadarRoster* roster,
                               const HudPlayerExclusions* exclusions, ReachHistoryPoint& position,
                               std::vector<ReachHistoryCandidate>& candidates);

bool read_reach_history_models(JNIEnv* env, GameVersion version, jclass client_type, jobject local,
                               world_entities::WorldEntityFrame& entities, const ReachHistory& history,
                               const ReachHistoryPoint& origin, std::vector<std::array<double, 16>>& models);

}
