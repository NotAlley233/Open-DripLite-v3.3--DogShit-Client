#pragma once

#include <jni.h>

#include <cstdint>

namespace opendrip {

enum class GameVersion;
class HudPlayerExclusions;
class HudRadarRoster;
struct WriteDelayFrame;
struct WriteDelaySnapshot;

namespace world_entities {
class WorldEntityFrame;
}

// The caller checks the stage's host readiness before sampling the local player.
bool read_write_delay_frame(JNIEnv* env, GameVersion version, jclass client_type, jobject player,
                            bool require_weapon, bool allow_axe, const WriteDelaySnapshot& state,
                            std::int64_t timestamp_millis, WriteDelayFrame& output);

// Call when stage 2 reaches candidate selection. The shared world frame preserves traversal order.
bool read_write_delay_candidates(JNIEnv* env, GameVersion version, jclass client_type, jobject player,
                                 world_entities::WorldEntityFrame& entities, const WriteDelaySnapshot& state,
                                 bool team_identity, bool team_prefix, const HudRadarRoster* roster,
                                 const HudPlayerExclusions* exclusions, WriteDelayFrame& output);

}
