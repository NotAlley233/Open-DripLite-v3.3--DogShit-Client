#pragma once

#include "../../modules/visual/radar.hpp"
#include "../../modules/settings/friends_roster.hpp"

namespace opendrip {

enum class GameVersion;
class HudPlayerExclusions;

namespace world_entities {
class EntitySample;
class WorldEntityFrame;
}

struct HudRadarRosterState {
    OpenDripJvmHudRadarRosterV1 settings{};
    HudRadarRoster members;
};

class HudRadarReader {
public:
    bool sample(JNIEnv* env, GameVersion version, jclass client_type, world_entities::EntitySample& local_player,
                float partial, const OpenDripJvmHudRadarV1& settings,
                const OpenDripJvmHudRadarPolicyV1& policy,
                const HudRadarRosterState& roster,
                const HudPlayerExclusions* exclusions,
                std::vector<HudRadarPoint>& points,
                world_entities::WorldEntityFrame& frame);
    std::optional<HudRadarView> view(JNIEnv* env, GameVersion version, jclass client_type,
                                     world_entities::EntitySample& local_player, float partial);
};

}
