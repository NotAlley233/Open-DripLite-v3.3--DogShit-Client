#pragma once

#include <jni.h>

#include <vector>

#include "../../modules/visual/fireballs_warning.hpp"

namespace opendrip {

enum class GameVersion;

namespace world_entities {
class WorldEntityFrame;
}

bool read_fireball_warning_entities(JNIEnv* env, GameVersion version, jclass client_type,
                                    world_entities::WorldEntityFrame& frame,
                                    const FireballWarningCamera& camera, bool arrows,
                                    std::vector<FireballWarningEntity>& entities);

}
