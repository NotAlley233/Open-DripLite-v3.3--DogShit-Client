#pragma once

#include <jni.h>

namespace opendrip {

enum class GameVersion;
class HudPlayerExclusions;
struct PlayerExclusionRules;
namespace world_entities {
class WorldEntityFrame;
}

jmethodID bind_hud_player_name(JNIEnv* env, GameVersion version, jclass entity_type);

void sample_hud_player_exclusions(JNIEnv* env, GameVersion version, jclass client_type, jobject client,
                                  world_entities::WorldEntityFrame& entities, jobject player,
                                  const PlayerExclusionRules& rules,
                                  HudPlayerExclusions& exclusions);

}
