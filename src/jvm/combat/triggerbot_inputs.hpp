#pragma once

#include "../../modules/combat/triggerbot_selection.hpp"
#include "../visual/radar.hpp"

namespace opendrip {

std::optional<SecondaryAssociationSelection> read_secondary_association_selection(
    JNIEnv* env, GameVersion version, jclass client_type, world_entities::WorldEntityFrame& entities, jobject player,
    const SecondaryAssociationSelectionOptions& options, const OpenDripJvmHudRadarPolicyV1& policy,
    const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions);

}
