#pragma once

#include "../../modules/combat/sprint_reset.hpp"

#include <jni.h>

#include <cstdint>
#include <optional>

namespace opendrip {

enum class GameVersion;
namespace world_entities { class WorldEntityFrame; }

std::optional<Module1Hit> read_module1_hit(JNIEnv* env, GameVersion version, jclass client_type,
                                          jobject world, jobject player, world_entities::WorldEntityFrame& entities,
                                          int32_t associated_id);

}
