#pragma once

#include <jni.h>

namespace opendrip {

enum class GameVersion;
struct Module34Options;
struct Module34Frame;
namespace world_entities { class EntitySample; }

// Adds item and inventory observations using references from the current frame.
void read_module34_inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject player,
                          const Module34Options& options, Module34Frame& frame,
                          world_entities::EntitySample* player_sample = nullptr);

}
