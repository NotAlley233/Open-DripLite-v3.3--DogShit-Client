#include "backtrack_inputs.hpp"

#include "../minecraft.hpp"
#include "../visual/radar_colors.hpp"
#include "aim_assist_inputs.hpp"
#include "../world_entities.hpp"
#include "../../modules/utility/anti_bot.hpp"

#include <windows.h>

#include <cmath>
#include <optional>
#include <utility>

namespace opendrip {

bool read_native_read_gate_inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject world, jobject player,
                                  const NativeReadGatePolicy& policy, const OpenDripJvmHudRadarPolicyV1& radar_policy,
                                  const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions,
                                  bool allow_axe, NativeReadGateFrame& frame,
                                  world_entities::WorldEntityFrame* entities) {
    using namespace world_entities;
    if (!env || !client_type || !world || !player || env->ExceptionCheck()) {
        return false;
    }
    const auto holds_weapon = policy.require_weapon ? read_association_weapon(env, version, client_type, player, allow_axe)
                                                    : std::optional<bool>{false};
    if (!holds_weapon) {
        return false;
    }
    if (policy.require_weapon && !*holds_weapon) {
        frame.holds_weapon = false;
        frame.candidates.clear();
        return true;
    }

    const LocalFrame refs(env, 24);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env, client_type);
    const auto& profile = entity_profile(version);
    const bool legacy = version == GameVersion::legacy;
    const auto entity_type = lookup.find(profile.entity_type);
    const auto living_type = lookup.find(legacy ? "pr" : "bvi");
    const auto player_type = lookup.find(legacy ? "wn" : "coy");
    if (!entity_type || !living_type || !player_type || !env->IsInstanceOf(player, player_type)) {
        return false;
    }

    const auto yaw_field = get_field(env, entity_type, legacy ? "y" : "aA", "F");
    const auto hurt_time = get_field(env, living_type, legacy ? "au" : "aN", "I");
    const auto health = get_method(env, living_type, legacy ? "bn" : "eD", "()F");
    const auto dead = bind_death_flag(env, version, entity_type, living_type);
    const bool team_identity = policy.exclude_teammates && radar_policy.match_team_object;
    const bool team_prefix = policy.exclude_teammates && radar_policy.match_team_prefix;
    const auto* active_roster = policy.exclude_listed && !roster.members.empty() ? &roster.members : nullptr;
    const auto* active_exclusions = policy.exclude_classified_players && exclusions && !exclusions->empty()
        ? exclusions : nullptr;
    Coordinates coordinates;
    HudRadarColors colors;
    NativeReadGatePosition local_position;
    if (!yaw_field || !hurt_time || !health || !dead ||
        !coordinates.bind_current(env, lookup, entity_type, profile) ||
        !colors.bind(env, lookup, version, entity_type, false, team_identity, team_prefix, true,
                     active_roster || active_exclusions) ||
        !coordinates.current(env, player, local_position)) {
        return false;
    }
    const float local_yaw = env->GetFloatField(player, yaw_field);
    if (clear_jni_error(env)) {
        return false;
    }

    std::vector<NativeReadGateCandidate> candidates;
    if (!visit_world_entities(env, version, world, entities, [&](EntitySample& sample) {
        const auto entity = sample.entity;
        if (!env->IsInstanceOf(entity, player_type)) {
            return true;
        }
        const bool unavailable = env->GetBooleanField(entity, dead);
        if (clear_jni_error(env)) {
            return false;
        }
        if (unavailable) {
            return true;
        }
        const float entity_health = env->CallFloatMethod(entity, health);
        if (clear_jni_error(env)) {
            return false;
        }
        if (entity_health <= 0.f || env->IsSameObject(entity, player)) {
            return true;
        }
        if (active_roster) {
            const auto member = colors.memberships(env, entity, active_roster, nullptr);
            if (!member || member->listed) {
                return member.has_value();
            }
        }
        if (team_identity || team_prefix) {
            const auto same_team = colors.same_team(env, player, entity, team_identity, team_prefix);
            if (!same_team || *same_team) {
                return same_team.has_value();
            }
        }
        if (active_exclusions) {
            const auto member = colors.memberships(env, entity, nullptr, active_exclusions);
            if (!member || member->excluded) {
                return member.has_value();
            }
        }

        NativeReadGateCandidate candidate;
        candidate.hurt_time = env->GetIntField(entity, hurt_time);
        if (clear_jni_error(env)) {
            return false;
        }
        if (candidate.hurt_time > 3) {
            return true;
        }
        if (!sample.current(env, coordinates, candidate.position)) {
            return false;
        }
        const auto id = colors.entity_id(env, entity);
        if (!id) {
            return false;
        }
        candidate.id = *id;
        candidate.health = std::isnan(entity_health) ? 20.f : entity_health;
        candidates.push_back(candidate);
        return true;
    })) {
        return false;
    }

    frame.holds_weapon = *holds_weapon;
    frame.local_position = local_position;
    frame.local_yaw = local_yaw;
    frame.candidates = std::move(candidates);
    return true;
}

void Minecraft::sample_backtrack(JNIEnv* env, GameVersion version, const NativeReadGatePolicy& policy, bool allow_axe,
                                 const OpenDripJvmHudRadarPolicyV1& colors, const HudRadarRosterState& roster,
                                 const HudPlayerExclusions* exclusions, world_entities::WorldEntityFrame* entities,
                                 bool allowed, uint64_t frame_millis, uint64_t secondary_activity,
                                 NativeReadGate& state) {
    const LocalFrame refs(env);
    const auto host = refs ? hud_sample_host(env) : std::nullopt;
    if (!host || !hud_sample_settings(env, *host)) {
        return;
    }
    NativeReadGateFrame frame;
    frame.frame_millis = frame_millis;
    frame.secondary_activity_millis = secondary_activity;
    if (allowed) {
        frame.attack_button_down = GetAsyncKeyState(VK_LBUTTON) < 0;
        frame.ready = read_native_read_gate_inputs(env, version, client_class_, host->world, host->player,
                                                    policy, colors, roster, exclusions, allow_axe, frame, entities);
    }
    state.stage2(policy, frame);
}

}
