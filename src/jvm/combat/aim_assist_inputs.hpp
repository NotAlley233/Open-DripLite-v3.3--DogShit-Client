#pragma once

#include "../../modules/combat/aim_assist.hpp"
#include "../visual/radar.hpp"

namespace opendrip {

class MouseSensitivityCache;
class ViewOverride;
namespace world_entities {
class EntitySample;
}

// The caller keeps the live client reference and retained entity wrappers through submission.
struct TrackedAssociationHostSnapshot {
    jobject client, player;
    world_entities::EntitySample* local_player = nullptr;
    jobject settings = nullptr;
    MouseSensitivityCache* sensitivity = nullptr;
};

struct TrackedAssociationTurnInput {
    std::optional<TrackedAssociationTurnSample> sample;
};

std::optional<bool> read_association_weapon(JNIEnv* env, GameVersion version, jclass client_type, jobject player,
                                            bool allow_axe);

void run_tracked_association_phase6(JNIEnv* env, GameVersion version, jclass client_type,
                                   const TrackedAssociationHostSnapshot& host,
                                   world_entities::WorldEntityFrame& entities, const TrackedAssociationOptions& options,
                                   const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster,
                                   const HudPlayerExclusions* exclusions, const TrackedAssociationFrame& frame,
                                   const std::function<bool()>& attack_active, float partial, const ViewOverride* view,
                                   TrackedAssociation& state);
world_entities::EntitySample* read_tracked_association_turn_target(
    JNIEnv* env, GameVersion version, jclass client_type, world_entities::WorldEntityFrame& entities,
    int32_t target_mode, int32_t candidate_id);
std::optional<TrackedAssociationTurnInput> read_tracked_association_turn_inputs(
    JNIEnv* env, GameVersion version, jclass client_type, world_entities::EntitySample& local,
    world_entities::EntitySample& target, int32_t point_mode, float partial);
bool apply_tracked_association_entity_turn(JNIEnv* env, GameVersion version, jobject player, float x, float y,
                                           ViewOverride* view = nullptr);

}
