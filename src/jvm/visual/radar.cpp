#include "radar.hpp"

#include "radar_colors.hpp"
#include "../../modules/utility/anti_bot.hpp"
#include "../world_entities.hpp"

#include <cmath>

namespace opendrip {

namespace {

using namespace world_entities;

bool finite(HudRadarPosition position) {
    return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z);
}

std::optional<HudRadarPosition> read_center(JNIEnv* env, EntitySample& local_player, const Coordinates& coordinates,
                                             float partial) {
    HudRadarPosition center;
    return local_player.interpolated(env, coordinates, partial, center) && finite(center)
        ? std::optional(center) : std::nullopt;
}

bool append_points(JNIEnv* env, GameVersion version, jclass client_type, EntitySample& local_player, float partial,
                   const OpenDripJvmHudRadarV1& settings, const OpenDripJvmHudRadarPolicyV1& policy,
                   const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions,
                   std::vector<HudRadarPoint>& points, WorldEntityFrame& frame) {
    const auto player = local_player.entity;
    const auto& entity_binding = entity_profile(version);
    const JniClassLookup lookup(env, client_type);
    const auto entity_type = lookup.find(entity_binding.entity_type);
    const bool players_only = settings.entity_mode == 0;
    const bool can_show_players = settings.entity_mode != 1;
    const bool identity = can_show_players && policy.match_team_object;
    const bool prefix = can_show_players && policy.match_team_prefix;
    const bool dynamic = can_show_players && policy.use_player_name_color;
    const bool match_roster = can_show_players && !roster.members.empty() &&
                              (roster.settings.hide_members || roster.settings.tint_members);
    const auto* active_roster = match_roster ? &roster.members : nullptr;
    const auto* active_exclusions = can_show_players && exclusions && !exclusions->empty() ? exclusions : nullptr;
    const auto fireball_type = settings.show_fireballs ? lookup.find(entity_binding.fireball_type) : nullptr;
    Coordinates coordinates;
    EntityVitality vitality;
    HudRadarColors colors;
    if (!entity_type || !env->IsInstanceOf(player, entity_type) ||
        !coordinates.bind(env, lookup, entity_type, entity_binding) ||
        !vitality.bind(env, version, entity_type, lookup.find(version == GameVersion::legacy ? "pr" : "bvi")) ||
        !colors.bind(env, lookup, version, entity_type, dynamic, identity, prefix, true,
                     active_roster || active_exclusions)) {
        return false;
    }
    const auto center = read_center(env, local_player, coordinates, partial);
    if (!center) {
        return false;
    }

    const auto associated_id = policy.override_entity_color ? policy.entity_id : -1;
    const double radius_squared = static_cast<float>(settings.radius * settings.radius);
    const bool sampled = frame.visit(env, [&](EntitySample& sample) {
        const auto unavailable = sample.unavailable(env, vitality);
        if (!unavailable) {
            return false;
        }
        const auto entity = sample.entity;
        if (*unavailable || env->IsSameObject(player, entity)) {
            return true;
        }
        const bool is_player = sample.in_group(EntityGroup::players);
        if (settings.entity_mode == 1 && is_player) {
            return true;
        }
        const auto id = colors.entity_id(env, sample);
        if (!id) {
            return false;
        }
        bool listed = false;
        if (is_player && active_exclusions) {
            const auto excluded = colors.classified(env, sample, *active_exclusions);
            if (!excluded) {
                return false;
            }
            if (*excluded) {
                return true;
            }
        }
        if (is_player && active_roster) {
            const auto membership = colors.roster_member(env, sample, *active_roster);
            if (!membership) {
                return false;
            }
            listed = *membership;
            if (listed && roster.settings.hide_members) {
                return true;
            }
        }
        bool teammate = false;
        if (is_player) {
            const auto team = colors.same_team(env, player, sample, identity, prefix);
            if (!team) {
                return false;
            }
            teammate = *team;
            if (teammate && policy.hide_teammates) {
                return true;
            }
        }
        HudRadarPoint point{{}, {}, settings.other_red, settings.other_green, settings.other_blue};
        if (is_player) {
            point.red = settings.player_red;
            point.green = settings.player_green;
            point.blue = settings.player_blue;
            if (dynamic) {
                const auto rgb = colors.color(env, entity);
                if (!rgb) {
                    return false;
                }
                point.red = (*rgb)[0];
                point.green = (*rgb)[1];
                point.blue = (*rgb)[2];
            }
        }
        if (listed && roster.settings.tint_members) {
            point.red = roster.settings.red;
            point.green = roster.settings.green;
            point.blue = roster.settings.blue;
        } else if (teammate && policy.tint_teammates) {
            point.red = policy.teammate_red;
            point.green = policy.teammate_green;
            point.blue = policy.teammate_blue;
        } else if (*id == associated_id) {
            point.red = policy.entity_red;
            point.green = policy.entity_green;
            point.blue = policy.entity_blue;
        }
        if (!sample.current(env, coordinates, point.current)) {
            return false;
        }
        const double dx = point.current.x - center->x;
        const double dy = point.current.y - center->y;
        const double dz = point.current.z - center->z;
        if (!finite(point.current) || dy * dy + dx * dx + dz * dz > radius_squared) {
            return true;
        }
        if (!sample.previous(env, coordinates, point.previous)) {
            return false;
        }
        if (finite(point.previous)) {
            points.push_back(point);
        }
        return true;
    }, players_only ? EntityGroup::players : EntityGroup::living);
    if (!sampled || !fireball_type) {
        return sampled;
    }
    return frame.visit(env, [&](EntitySample& sample) {
        if (!sample.is_fireball(env, fireball_type)) {
            return true;
        }
        HudRadarPoint point{{}, {}, settings.fireball_red, settings.fireball_green, settings.fireball_blue};
        if (!sample.current(env, coordinates, point.current) || !sample.previous(env, coordinates, point.previous)) {
            return false;
        }
        if (finite(point.current) && finite(point.previous)) {
            points.push_back(point);
        }
        return true;
    }, EntityGroup::other);
}

}

bool HudRadarReader::sample(JNIEnv* env, GameVersion version, jclass client_type, EntitySample& local_player,
                            float partial, const OpenDripJvmHudRadarV1& settings,
                            const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster,
                            const HudPlayerExclusions* exclusions,
                            std::vector<HudRadarPoint>& points, WorldEntityFrame& frame) {
    points.clear();
    if (!env || !client_type || !local_player.entity || env->ExceptionCheck() || !std::isfinite(partial) ||
        settings.radius < 1 || settings.radius > 46340 || settings.entity_mode < 0 || settings.entity_mode > 2) {
        return false;
    }
    const LocalFrame locals(env, 40);
    if (!locals || !append_points(env, version, client_type, local_player, partial, settings, policy, roster,
                                   exclusions, points, frame)) {
        points.clear();
        return false;
    }
    return true;
}

std::optional<HudRadarView> HudRadarReader::view(JNIEnv* env, GameVersion version, jclass client_type,
                                                EntitySample& local_player, float partial) {
    const auto player = local_player.entity;
    if (!env || !client_type || !player || env->ExceptionCheck() || !std::isfinite(partial)) {
        return std::nullopt;
    }
    LocalFrame frame(env, 12);
    if (!frame) {
        return std::nullopt;
    }
    const auto& entity_binding = entity_profile(version);
    const JniClassLookup lookup(env, client_type);
    const auto entity_type = lookup.find(entity_binding.entity_type);
    Coordinates coordinates;
    if (!entity_type || !env->IsInstanceOf(player, entity_type) ||
        !coordinates.bind(env, lookup, entity_type, entity_binding)) {
        return std::nullopt;
    }
    const auto center = read_center(env, local_player, coordinates, partial);
    if (!center) {
        return std::nullopt;
    }
    const auto yaw = local_player.interpolated_yaw(env, version, lookup, entity_type, partial);
    if (!yaw || !std::isfinite(*yaw)) {
        return std::nullopt;
    }
    return HudRadarView{*center, *yaw, partial};
}

}
