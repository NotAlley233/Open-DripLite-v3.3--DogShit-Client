#pragma once

#include "../../modules/combat/backtrack.hpp"
#include "../visual/radar.hpp"

namespace opendrip {

// Populate the weapon, pose, and candidate observations for stage 2.
bool read_native_read_gate_inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject world, jobject player,
                                  const NativeReadGatePolicy& policy, const OpenDripJvmHudRadarPolicyV1& radar_policy,
                                  const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions,
                                  bool allow_axe, NativeReadGateFrame& frame,
                                  world_entities::WorldEntityFrame* entities = nullptr);

}
