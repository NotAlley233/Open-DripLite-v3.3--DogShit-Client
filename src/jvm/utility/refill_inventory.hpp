#pragma once

#include "../../modules/utility/refill_inventory_hint.hpp"

#include <jni.h>

#include <optional>
#include <string_view>

namespace opendrip {

enum class GameVersion;
namespace world_entities {
class EntitySample;
}

std::optional<HudInventoryHintCounts> read_hud_inventory(
    JNIEnv* env, GameVersion version, jclass client_type, world_entities::EntitySample& player,
    std::string_view first_effect_substring, std::optional<HudInventoryHintCounts> previous_counts);

}
