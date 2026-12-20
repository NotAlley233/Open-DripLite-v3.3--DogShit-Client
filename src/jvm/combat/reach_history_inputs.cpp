#include "reach_history_inputs.hpp"

#include "../visual/radar_colors.hpp"
#include "../world_entities.hpp"
#include "../../modules/combat/reach_history_layout.hpp"

namespace opendrip {

using namespace world_entities;

bool read_reach_history_sample(JNIEnv* env, GameVersion version, jclass client_type, jobject local,
                               WorldEntityFrame& entities, const OpenDripJvmReachHistoryV1& settings,
                               const OpenDripJvmHudRadarPolicyV1& radar_policy, const HudRadarRoster* roster,
                               const HudPlayerExclusions* exclusions, ReachHistoryPoint& position,
                               std::vector<ReachHistoryCandidate>& candidates) {
    const LocalFrame refs(env, 24);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env, client_type);
    const auto& profile = entity_profile(version);
    const auto entity_type = lookup.find(profile.entity_type);
    const auto player_type = lookup.find(version == GameVersion::legacy ? "wn" : "coy");
    const bool identity = settings.exclude_teammates && radar_policy.match_team_object;
    const bool prefix = settings.exclude_teammates && radar_policy.match_team_prefix;
    Coordinates coordinates;
    HudRadarColors colors;
    if (!entity_type || !player_type || !coordinates.bind_current(env, lookup, entity_type, profile) ||
        !colors.bind(env, lookup, version, entity_type, false, identity, prefix, true, roster || exclusions) ||
        !coordinates.current(env, local, position)) {
        return false;
    }
    return entities.visit(env, [&](EntitySample& sample) {
        const auto entity = sample.entity;
        if (!env->IsInstanceOf(entity, player_type) || env->IsSameObject(local, entity)) {
            return true;
        }
        if (roster || exclusions) {
            const auto membership = colors.memberships(env, entity, roster, exclusions);
            if (!membership || membership->listed || membership->excluded) {
                return membership.has_value();
            }
        }
        if (identity || prefix) {
            const auto teammate = colors.same_team(env, local, entity, identity, prefix);
            if (!teammate || *teammate) {
                return teammate.has_value();
            }
        }
        ReachHistoryCandidate candidate;
        if (!sample.current(env, coordinates, candidate.position)) {
            return false;
        }
        const auto id = colors.entity_id(env, entity);
        if (!id) {
            return false;
        }
        candidate.id = *id;
        candidates.push_back(candidate);
        return true;
    });
}

bool read_reach_history_models(JNIEnv* env, GameVersion version, jclass client_type, jobject local,
                               WorldEntityFrame& entities, const ReachHistory& history,
                               const ReachHistoryPoint& origin, std::vector<std::array<double, 16>>& models) {
    if (history.empty()) {
        return true;
    }
    const LocalFrame refs(env, 16);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env, client_type);
    const auto entity_type = lookup.find(entity_profile(version).entity_type);
    const auto player_type = lookup.find(version == GameVersion::legacy ? "wn" : "coy");
    HudRadarColors colors;
    if (!entity_type || !player_type ||
        !colors.bind(env, lookup, version, entity_type, false, false, false, true, false)) {
        return false;
    }
    const BodyHeight body_height(env, lookup, entity_type, version == GameVersion::legacy);
    return entities.visit(env, [&](EntitySample& sample) {
        const auto entity = sample.entity;
        if (!env->IsInstanceOf(entity, player_type) || env->IsSameObject(local, entity)) {
            return true;
        }
        const auto id = colors.entity_id(env, entity);
        if (!id) {
            return false;
        }
        const auto* positions = history.find(*id);
        if (!positions || positions->size() < 2) {
            return true;
        }
        const auto height = body_height.read_finite(env, entity);
        if (!height) {
            return false;
        }
        const auto boxes = layout_reach_history(*positions, origin, *height);
        models.insert(models.end(), boxes.begin(), boxes.end());
        return true;
    });
}

}
