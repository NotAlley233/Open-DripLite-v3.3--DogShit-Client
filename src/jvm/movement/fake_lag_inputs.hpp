#pragma once

#include "../../modules/movement/fake_lag.hpp"

#include <jni.h>

namespace opendrip {

enum class GameVersion;
class HudPlayerExclusions;
class HudRadarRoster;
namespace world_entities { class EntitySample; class WorldEntityFrame; }

PositionTrailCaptureFrame position_trail_inputs(JNIEnv* env, GameVersion version, jclass client_type,
                                               world_entities::EntitySample& player, bool allow_axe);
std::optional<bool> has_position_trail_candidate(JNIEnv* env, GameVersion version, jclass client_type,
                                                 world_entities::WorldEntityFrame& entities, jobject player,
                                                 const PositionTrailPositionReader& position, const HudRadarRoster* roster,
                                                 const HudPlayerExclusions* exclusions);

}
