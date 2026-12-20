#pragma once

#include <jni.h>

#include <vector>

#include "../../modules/visual/item_esp.hpp"

namespace opendrip {

enum class GameVersion;
namespace world_entities { class WorldEntityFrame; }

bool read_dropped_item_inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject world,
                              bool allow_axe, std::vector<DroppedItemSample>& items,
                              world_entities::WorldEntityFrame* entities = nullptr, const DroppedItemRange& range = {},
                              const DroppedItemCategories* categories = nullptr);

}
