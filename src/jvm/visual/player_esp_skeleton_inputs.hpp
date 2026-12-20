#pragma once

#include <jni.h>

#include <cstdint>
#include <optional>
#include <vector>

#include "../../modules/visual/name_tags_equipment.hpp"
#include "../../modules/visual/player_esp_skeleton.hpp"
#include "name_tags_inputs.hpp"

struct OpenDripJvmHudRadarPolicyV1;

namespace opendrip {

enum class GameVersion;
class HudPlayerExclusions;
struct HudRadarRosterState;
struct WorldViewEndpoints;

struct PlayerSkeletonInputs {
    std::vector<PlayerSkeletonRecord> primary;
    std::vector<PlayerSkeletonRecord> alternate;
    // Each requested input vector has one entry per primary record in the same order.
    std::vector<std::optional<PlayerTagInputs>> primary_tags;
    std::vector<PlayerTagEquipment> primary_equipment;
};

struct PlayerSkeletonCaptureOptions {
    bool hide_excluded;
    std::int32_t associated_id;
    bool read_tags;
    bool read_equipment_armor;
    bool read_equipment_held;
};

namespace world_entities {
class EntitySample;
class WorldEntityFrame;
}

bool read_player_skeleton_inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject world,
                                 world_entities::EntitySample& local_player, jobject camera_entity,
                                 std::optional<WorldViewEndpoints>& view_endpoints, const OpenDripJvmHudRadarPolicyV1& policy,
                                 const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions,
                                 const PlayerSkeletonCaptureOptions& options,
                                 PlayerSkeletonInputs& output, world_entities::WorldEntityFrame& entities);

}
