#include "../minecraft.hpp"

#include "radar_colors.hpp"
#include "../world_entities.hpp"
#include "../../modules/utility/anti_bot.hpp"
#include "../../modules/visual/chams_render.hpp"

namespace opendrip {
namespace {

using Module14Position = std::array<double, 3>;

Module14Position interpolate_module14_position(const Module14Position& previous,
                                              const Module14Position& current, double partial) {
    return {previous[0] + (current[0] - previous[0]) * partial,
            previous[1] + (current[1] - previous[1]) * partial,
            previous[2] + (current[2] - previous[2]) * partial};
}

}

bool Minecraft::sample_module14_entities(JNIEnv* env, GameVersion version, const OpenDripJvmHudRadarPolicyV1& policy,
                                         const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions,
                                         bool hide_excluded, int32_t associated_id,
                                         std::vector<Module14Record>& records) {
    using namespace world_entities;

    records.clear();
    const LocalFrame locals(env, 32);
    const auto host = locals ? hud_sample_host(env) : std::nullopt;
    const auto camera = host && camera_entity_ ? checked_jni(env, env->GetObjectField(host->client, camera_entity_))
                                               : nullptr;
    if (!camera) {
        return false;
    }
    if (world_entities_.empty()) {
        return true;
    }

    const bool legacy = version == GameVersion::legacy;
    const JniClassLookup lookup(env, client_class_);
    const auto& profile = entity_profile(version);
    const auto entity_type = lookup.find(profile.entity_type);
    const auto living_type = lookup.find(legacy ? "pr" : "bvi");
    if (!entity_type || !living_type) {
        return false;
    }
    const auto sneaking = get_method(env, entity_type, legacy ? "av" : "ci", "()Z");
    const auto can_see = get_method(env, living_type, legacy ? "t" : "E", legacy ? "(Lpk;)Z" : "(Lbum;)Z");
    const auto partial = read_render_partial_tick(env, version, client_class_, host->client);
    const bool check_roster = !roster.members.empty();
    const bool check_exclusions = hide_excluded && exclusions && !exclusions->empty();
    HudRadarColors colors;
    Coordinates coordinates;
    if (!partial || !coordinates.bind(env, lookup, entity_type, profile) ||
        !colors.bind(env, lookup, version, entity_type, false, policy.match_team_object, policy.match_team_prefix,
                     true, check_roster || check_exclusions)) {
        return false;
    }

    Module14Position previous, current;
    if (!coordinates.previous(env, camera, previous) || !coordinates.current(env, camera, current)) {
        return false;
    }
    auto origin = interpolate_module14_position(previous, current, *partial);
    if (!legacy) {
        const auto eye_height = read_entity_eye_height(env, version, camera);
        if (!eye_height) {
            return false;
        }
        origin[1] += *eye_height;
    }

    const bool read = world_entities_.visit(env, [&](EntitySample& sample) {
        const auto target = sample.entity;
        if (env->IsSameObject(target, host->player)) {
            return true;
        }

        Module14Record record;
        if (check_roster) {
            const auto membership = colors.memberships(env, target, &roster.members, nullptr);
            if (!membership) {
                return false;
            }
            record.roster_match = membership->listed;
            if (record.roster_match && roster.settings.hide_members) {
                return true;
            }
        }
        const auto team = colors.same_team(env, host->player, target, policy.match_team_object, policy.match_team_prefix);
        if (!team) {
            return false;
        }
        record.teammate = *team;
        if (record.teammate && policy.hide_teammates) {
            return true;
        }
        if (check_exclusions) {
            const auto membership = colors.memberships(env, target, nullptr, exclusions);
            if (!membership) {
                return false;
            }
            if (membership->excluded) {
                return true;
            }
        }

        Module14Position target_previous, target_current;
        if (!coordinates.previous(env, target, target_previous) || !coordinates.current(env, target, target_current)) {
            return false;
        }
        auto position = interpolate_module14_position(target_previous, target_current, *partial);
        if (sneaking && env->CallBooleanMethod(target, sneaking) == JNI_TRUE) {
            position[1] -= 0.125;
        }
        if (clear_jni_error(env)) {
            return false;
        }
        record.primary_color = can_see && env->CallBooleanMethod(host->player, can_see, target) == JNI_TRUE;
        if (clear_jni_error(env)) {
            return false;
        }
        const auto id = colors.entity_id(env, target);
        if (!id) {
            return false;
        }
        record.associated = *id == associated_id;
        record.translation = {static_cast<float>(position[0] - origin[0]), static_cast<float>(position[1] - origin[1]),
                              static_cast<float>(position[2] - origin[2])};
        records.push_back(record);
        return true;
    }, EntityGroup::players);
    if (!read) {
        records.clear();
    }
    return read;
}

}
