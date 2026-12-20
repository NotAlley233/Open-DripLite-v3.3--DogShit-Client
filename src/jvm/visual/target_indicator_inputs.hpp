#pragma once

#include "../../modules/visual/target_indicator.hpp"
#include "radar.hpp"

namespace opendrip {

struct FireballWarningCamera;

std::optional<AssociatedMarkerInput> read_associated_marker_input(
    JNIEnv* env, GameVersion version, jclass client_type, world_entities::WorldEntityFrame& entities,
    world_entities::EntitySample& player, jobject options,
    int32_t id, int32_t mode, const FireballWarningCamera& camera, const OpenDripJvmHudRadarPolicyV1& policy,
    const HudRadarRosterState& roster, uint64_t now_ms,
    std::optional<std::array<float, 3>> color_override = std::nullopt);

}
