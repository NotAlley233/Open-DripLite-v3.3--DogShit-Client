#include "lag_range_inputs.hpp"

#include "../minecraft.hpp"
#include "../visual/radar_colors.hpp"
#include "aim_assist_inputs.hpp"
#include "../world_entities.hpp"
#include "../../modules/utility/anti_bot.hpp"
#include "../../modules/settings/friends_roster.hpp"
#include "../../modules/combat/lag_range.hpp"

#include <utility>

namespace opendrip {
namespace {

using namespace world_entities;

bool read_timing(JNIEnv* env, GameVersion version, jclass client_type, jobject player, bool active,
                 WriteDelayFrame& frame) {
    const LocalFrame refs(env, 12);
    if (!refs) {
        return false;
    }
    const bool legacy = version == GameVersion::legacy;
    const JniClassLookup lookup(env, client_type);
    const auto entity = lookup.find(entity_profile(version).entity_type);
    const auto living = lookup.find(legacy ? "pr" : "bvi");
    if (!entity || !living || !env->IsInstanceOf(player, living)) {
        return false;
    }
    const auto age = get_field(env, entity, legacy ? "W" : "af", "I");
    const auto attack_age = get_field(env, living, legacy ? "bl" : "cc", "I");
    const auto attack_target = get_field(env, living, legacy ? "bk" : "cb", legacy ? "Lpr;" : "Lbvi;");
    if (!age || !attack_age || !attack_target) {
        return false;
    }
    frame.player_age = env->GetIntField(player, age);
    if (clear_jni_error(env)) {
        return false;
    }
    frame.last_attack_age = env->GetIntField(player, attack_age);
    if (clear_jni_error(env)) {
        return false;
    }
    const auto target = env->GetObjectField(player, attack_target);
    if (clear_jni_error(env)) {
        return false;
    }
    if (!target && !active) {
        return true;
    }
    const auto hurt = get_field(env, living, legacy ? "au" : "aN", "I");
    if (!hurt) {
        return false;
    }
    if (target) {
        frame.attack_target_hurt_time = env->GetIntField(target, hurt);
        if (clear_jni_error(env)) {
            return false;
        }
    }
    if (active) {
        frame.player_hurt_time = env->GetIntField(player, hurt);
    }
    return !clear_jni_error(env);
}

}

bool read_write_delay_frame(JNIEnv* env, GameVersion version, jclass client_type, jobject player,
                            bool require_weapon, bool allow_axe, const WriteDelaySnapshot& state,
                            std::int64_t timestamp_millis, WriteDelayFrame& output) {
    if (!env || !client_type || !player || env->ExceptionCheck()) {
        return false;
    }
    WriteDelayFrame frame;
    frame.ready = true;
    frame.timestamp_millis = timestamp_millis;
    if (state.stage_countdown <= 1) {
        if (require_weapon) {
            const auto held = read_association_weapon(env, version, client_type, player, allow_axe);
            if (!held) {
                return false;
            }
            frame.holds_weapon = *held;
        }
        if ((!require_weapon || frame.holds_weapon) &&
            !read_timing(env, version, client_type, player, state.mode != WriteDelayMode::idle, frame)) {
            return false;
        }
    }
    output = std::move(frame);
    return true;
}

bool read_write_delay_candidates(JNIEnv* env, GameVersion version, jclass client_type, jobject player,
                                 WorldEntityFrame& entities, const WriteDelaySnapshot& state,
                                 bool team_identity, bool team_prefix, const HudRadarRoster* roster,
                                 const HudPlayerExclusions* exclusions, WriteDelayFrame& output) {
    const bool idle = state.mode == WriteDelayMode::idle;
    if (state.mode == WriteDelayMode::full || (!idle && state.target_entity_id == 0) || entities.empty()) {
        output.candidates.clear();
        return true;
    }
    if (!env || !client_type || !player || env->ExceptionCheck()) {
        return false;
    }
    const LocalFrame refs(env, 24);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env, client_type);
    const auto& profile = entity_profile(version);
    const auto entity_type = lookup.find(profile.entity_type);
    const auto player_type = lookup.find(version == GameVersion::legacy ? "wn" : "coy");
    const bool identity = idle && team_identity;
    const bool prefix = idle && team_prefix;
    const auto* active_roster = idle && roster && !roster->empty() ? roster : nullptr;
    const auto* active_exclusions = idle && exclusions && !exclusions->empty() ? exclusions : nullptr;
    const bool check_membership = active_roster || active_exclusions;
    Coordinates coordinates;
    HudRadarColors colors;
    if (!entity_type || !player_type || !env->IsInstanceOf(player, player_type) ||
        !coordinates.bind_current(env, lookup, entity_type, profile) ||
        !colors.bind(env, lookup, version, entity_type, false, identity, prefix, true, check_membership)) {
        return false;
    }
    std::vector<WriteDelayCandidate> candidates;
    const bool sampled = entities.visit(env, [&](EntitySample& sample) {
        const auto entity = sample.entity;
        if (!env->IsInstanceOf(entity, player_type) || (idle && env->IsSameObject(player, entity))) {
            return true;
        }
        if (identity || prefix) {
            const auto teammate = colors.same_team(env, player, entity, identity, prefix);
            if (!teammate || *teammate) {
                return teammate.has_value();
            }
        }
        if (check_membership) {
            const auto membership = colors.memberships(env, entity, active_roster, active_exclusions);
            if (!membership || membership->listed || membership->excluded) {
                return membership.has_value();
            }
        }
        const auto id = colors.entity_id(env, entity);
        if (!id) {
            return false;
        }
        if (!idle && *id != state.target_entity_id) {
            return true;
        }
        WriteDelayCandidate candidate;
        candidate.entity_id = *id;
        candidate.eligible = idle;
        if (!sample.current(env, coordinates, candidate.position)) {
            return false;
        }
        candidates.push_back(candidate);
        return true;
    });
    if (!sampled || (!candidates.empty() && !coordinates.current(env, player, output.player_position))) {
        return false;
    }
    output.candidates = std::move(candidates);
    return true;
}

void Minecraft::sample_lag_range(JNIEnv* env, GameVersion version, const OpenDripJvmLagRangeV1& settings,
                                 const OpenDripJvmHudRadarPolicyV1& colors, const HudRadarRosterState& roster,
                                 const HudPlayerExclusions* exclusions, world_entities::WorldEntityFrame* entities,
                                 bool allowed, uint64_t frame_millis, WriteDelayState& state, std::mt19937& random) {
    const LocalFrame refs(env);
    const auto host = refs ? hud_sample_host(env) : std::nullopt;
    if (!host || !hud_sample_settings(env, *host)) {
        return;
    }
    const auto& snapshot = state.snapshot();
    WriteDelayFrame frame;
    if (allowed && read_write_delay_frame(env, version, client_class_, host->player, settings.require_weapon != 0,
                                          settings.allow_axe != 0, snapshot, static_cast<int64_t>(frame_millis), frame) &&
        entities && snapshot.stage_countdown <= 1 && snapshot.release_countdown <= 0 &&
        (!settings.require_weapon || frame.holds_weapon)) {
        read_write_delay_candidates(env, version, client_class_, host->player, *entities, snapshot,
            settings.exclude_teammates && colors.match_team_object, settings.exclude_teammates && colors.match_team_prefix,
            settings.exclude_listed ? &roster.members : nullptr, settings.exclude_classified_players ? exclusions : nullptr,
            frame);
    }
    state.stage2(frame, settings.require_weapon != 0, [&] {
        const auto low = static_cast<double>(random());
        const auto high = static_cast<double>(random());
        return (low + high * 0x1p32) * 0x1p-64;
    });
}

}
