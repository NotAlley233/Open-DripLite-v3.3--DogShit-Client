#pragma once

#include "../../modules/utility/auto_item.hpp"
#include <opendrip/jvm.h>

#include <jni.h>

namespace opendrip {

enum class GameVersion;
class HudPlayerExclusions;
struct HudRadarRosterState;
namespace world_entities { class WorldEntityFrame; }

struct BlockingAxeInput {
    jobject inventory = nullptr;
    jfieldID selected = nullptr;
    jint selected_slot = 0;
    int32_t decision = blocking_axe_restore;
};

// The inventory reference is owned by the caller's active JNI local frame.
std::optional<BlockingAxeInput> read_blocking_axe(
    JNIEnv* env, GameVersion version, jclass client_type, world_entities::WorldEntityFrame& entities, jobject player,
    const BlockingAxeOptions& options, const OpenDripJvmHudRadarPolicyV1& policy,
    const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions);

bool write_blocking_axe_slot(JNIEnv* env, const BlockingAxeInput& input, int32_t slot);

}
