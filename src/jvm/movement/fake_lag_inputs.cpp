#include "fake_lag_inputs.hpp"

#include "../combat/aim_assist_inputs.hpp"
#include "../visual/radar_colors.hpp"
#include "../world_entities.hpp"
#include "../../modules/settings/friends_roster.hpp"
#include "../../modules/utility/anti_bot.hpp"

namespace opendrip {

namespace {

using namespace world_entities;

std::optional<PositionTrailPoint> read_player_position(JNIEnv* env, GameVersion version, jclass client_type,
                                                       EntitySample& player) {
    const LocalFrame refs(env, 16);
    if (!refs) {
        return std::nullopt;
    }
    const JniClassLookup lookup(env, client_type);
    const auto& entity = entity_profile(version);
    const auto entity_type = lookup.find(entity.entity_type);
    Coordinates coordinates;
    PositionTrailPoint position;
    return entity_type && env->IsInstanceOf(player.entity, entity_type) &&
           coordinates.bind_current(env, lookup, entity_type, entity) && player.current(env, coordinates, position)
        ? std::optional(position) : std::nullopt;
}

std::optional<jint> read_player_counter(JNIEnv* env, GameVersion version, jclass client_type, jobject player,
                                       PositionTrailCounter counter) {
    if (counter == PositionTrailCounter::player_age) {
        return read_entity_age(env, version, player);
    }
    const LocalFrame refs(env, 16);
    if (!refs) {
        return std::nullopt;
    }
    const JniClassLookup lookup(env, client_type);
    const bool legacy = version == GameVersion::legacy;
    const auto owner = lookup.find(legacy ? "pr" : "bvi");
    if (!owner || !env->IsInstanceOf(player, owner)) {
        return std::nullopt;
    }
    const auto field = get_field(env, owner, counter == PositionTrailCounter::last_attacker_age
                                 ? (legacy ? "bl" : "cc") : (legacy ? "au" : "aN"), "I");
    if (!field) {
        return std::nullopt;
    }
    const auto value = env->GetIntField(player, field);
    return clear_jni_error(env) ? std::nullopt : std::optional<std::int32_t>(value);
}

}

PositionTrailCaptureFrame position_trail_inputs(JNIEnv* env, GameVersion version, jclass client_type,
                                               EntitySample& player, bool allow_axe) {
    if (!env || !client_type || !player.entity || env->ExceptionCheck()) {
        return {};
    }
    return {
        true,
        [env, version, client_type, &player] {
            return read_player_position(env, version, client_type, player);
        },
        [env, version, client_type, &player, allow_axe] {
            return read_association_weapon(env, version, client_type, player.entity, allow_axe);
        },
        [env, version, client_type, &player](PositionTrailCounter counter) {
            constexpr std::array counters{EntityCounter::age, EntityCounter::last_attacker_age, EntityCounter::hurt_time};
            return player.counter(counters[static_cast<std::size_t>(counter)], [&] {
                return read_player_counter(env, version, client_type, player.entity, counter);
            });
        },
    };
}

std::optional<bool> has_position_trail_candidate(JNIEnv* env, GameVersion version, jclass client_type,
                                                 WorldEntityFrame& entities, jobject player,
                                                 const PositionTrailPositionReader& position, const HudRadarRoster* roster,
                                                 const HudPlayerExclusions* exclusions) {
    if (!env || !client_type || !player || env->ExceptionCheck()) {
        return std::nullopt;
    }
    if (entities.empty()) {
        return false;
    }
    const LocalFrame refs(env, 16);
    if (!refs) {
        return std::nullopt;
    }
    const JniClassLookup lookup(env, client_type);
    const auto& profile = entity_profile(version);
    const auto entity_type = lookup.find(profile.entity_type);
    const auto* active_roster = roster && !roster->empty() ? roster : nullptr;
    const auto* active_exclusions = exclusions && !exclusions->empty() ? exclusions : nullptr;
    const bool check_membership = active_roster || active_exclusions;
    Coordinates coordinates;
    HudRadarColors colors;
    if (!entity_type || !coordinates.bind_current(env, lookup, entity_type, profile) ||
        (check_membership && !colors.bind(env, lookup, version, entity_type, false, false, false, false, true))) {
        return std::nullopt;
    }

    bool found = false;
    const bool completed = entities.visit(env, [&](EntitySample& sample) {
        if (env->IsSameObject(sample.entity, player)) {
            return true;
        }
        if (check_membership) {
            const auto membership = colors.memberships(env, sample.entity, active_roster, active_exclusions);
            if (!membership || membership->listed || membership->excluded) {
                return membership.has_value();
            }
        }
        PositionTrailPoint candidate;
        if (!sample.current(env, coordinates, candidate)) {
            return false;
        }
        const auto local_position = position();
        if (!local_position) {
            return false;
        }
        found = is_within_position_trail_range(*local_position, candidate);
        return !found;
    }, EntityGroup::players);
    return found || completed ? std::optional{found} : std::nullopt;
}

}
