#pragma once

#include <jni.h>

namespace opendrip {

enum class GameVersion;

namespace world_entities {
class WorldEntityFrame;
}

// The result is a local reference owned by the caller's JNI frame.
jobject read_nearest_player(JNIEnv* env, GameVersion version, jclass client_type, jobject world, jobject player,
                            world_entities::WorldEntityFrame* entities = nullptr, float bearing = 45.0f,
                            float range = 7.0f);

}
