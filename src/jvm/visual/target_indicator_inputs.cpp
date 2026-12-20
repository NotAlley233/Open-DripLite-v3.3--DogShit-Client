#include "target_indicator_inputs.hpp"

#include "fireballs_camera.hpp"
#include "radar_colors.hpp"
#include "../world_entities.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {
namespace {

using namespace world_entities;

bool finite_position(const std::array<double, 3>& position) {
    return std::all_of(position.begin(), position.end(), [](double value) { return std::isfinite(value); });
}

std::array<float, 3> marker_color(JNIEnv* env, const JniClassLookup& lookup, GameVersion version, jclass entity_type,
                                  jobject player, world_entities::EntitySample& sample, bool is_player,
                                  const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster) {
    const std::array base{policy.entity_red, policy.entity_green, policy.entity_blue};
    const bool roster_tint = roster.settings.tint_members != 0;
    HudRadarColors colors;
    if (!is_player || !colors.bind(env, lookup, version, entity_type, false, policy.match_team_object,
                                   policy.match_team_prefix, false, roster_tint)) {
        return base;
    }
    const bool listed = roster_tint && colors.roster_member(env, sample, roster.members).value_or(false);
    const auto teammate = colors.same_team(env, player, sample, policy.match_team_object, policy.match_team_prefix);
    if (listed) {
        return {roster.settings.red, roster.settings.green, roster.settings.blue};
    }
    if (policy.tint_teammates && teammate.value_or(false)) {
        return {policy.teammate_red, policy.teammate_green, policy.teammate_blue};
    }
    return base;
}

std::optional<AssociatedMarkerInput> sample_target(
    JNIEnv* env, GameVersion version, const JniClassLookup& lookup, jclass type, jclass player_type,
    EntitySample& sample, EntitySample& player, jobject options, int32_t mode, const FireballWarningCamera& camera,
    const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster, uint64_t now_ms,
    std::optional<std::array<float, 3>> color_override) {
    const LocalFrame locals(env, 24);
    if (!locals) {
        return std::nullopt;
    }
    const bool legacy = version == GameVersion::legacy;
    const auto target = sample.entity;
    AssociatedMarkerInput input;
    Coordinates coordinates;
    if (!coordinates.bind(env, lookup, type, entity_profile(version)) ||
        !sample.current(env, coordinates, input.target_position) ||
        !sample.previous(env, coordinates, input.target_previous_position) ||
        !finite_position(input.target_position) || !finite_position(input.target_previous_position)) {
        return std::nullopt;
    }
    const bool is_player = sample.in_group(EntityGroup::players);
    input.legacy = legacy;
    input.mode = mode;
    input.partial_tick = camera.partial;
    input.camera_position = camera.position;
    input.frame_millis = now_ms;
    input.rgb = color_override
        ? *color_override
        : marker_color(env, lookup, version, type, player.entity, sample, is_player, policy, roster);

    if (mode != 1) {
        const auto height = sample.body_height([&] { return BodyHeight(env, lookup, type, legacy).read(env, target); });
        if (!height || !std::isfinite(*height)) {
            return std::nullopt;
        }
        input.target_height = *height;
        return input;
    }
    if (!std::isfinite(camera.partial)) {
        return std::nullopt;
    }
    const auto crouching = sample.sneaking(env, get_method(env, type, legacy ? "av" : "ci", "()Z"));
    if (!crouching) {
        return std::nullopt;
    }
    input.box.small_offset = *crouching;
    if (is_player && !*crouching) {
        if (!player.current(env, coordinates, input.box.player_position) || !finite_position(input.box.player_position)) {
            return std::nullopt;
        }
        const double dx = input.target_position[0] - input.box.player_position[0];
        const double dy = input.target_position[1] - input.box.player_position[1];
        const double dz = input.target_position[2] - input.box.player_position[2];
        input.box.nearby_player_offset = dx * dx + dy * dy + dz * dz < 100.0 &&
                                         sample.below_name_score(env, lookup, player_type, legacy).value_or(false);
    }
    const auto yaw = player.interpolated_yaw(env, version, lookup, type, camera.partial);
    const auto pitch = player.interpolated_pitch(env, version, type, camera.partial);
    const auto camera_mode = read_world_camera_mode(env, version, options);
    if (!yaw || !pitch || !std::isfinite(*yaw) || !std::isfinite(*pitch) || !camera_mode) {
        return std::nullopt;
    }
    const auto eye = sample.eye_height(env, get_method(env, type, legacy ? "aS" : "cS", "()F"));
    if (!eye || !std::isfinite(*eye)) {
        return std::nullopt;
    }
    input.box.eye_height = *eye;
    input.box.yaw = *yaw;
    input.box.pitch = *pitch;
    input.box.camera_mode = *camera_mode;
    return input;
}

}

std::optional<AssociatedMarkerInput> read_associated_marker_input(
    JNIEnv* env, GameVersion version, jclass client_type, WorldEntityFrame& entities, EntitySample& player, jobject options,
    int32_t id, int32_t mode, const FireballWarningCamera& camera, const OpenDripJvmHudRadarPolicyV1& policy,
    const HudRadarRosterState& roster, uint64_t now_ms, std::optional<std::array<float, 3>> color_override) {
    const JniClassLookup lookup(env, client_type);
    const bool legacy = version == GameVersion::legacy;
    const auto type = lookup.find(entity_profile(version).entity_type);
    const auto player_type = lookup.find(legacy ? "wn" : "coy");
    const auto id_field = type ? get_field(env, type, legacy ? "c" : "p", "I") : nullptr;
    if (!player_type || !id_field) {
        return std::nullopt;
    }
    auto* target = entities.find_by_id(env, id_field, id, EntityGroup::living);
    return target ? sample_target(env, version, lookup, type, player_type, *target, player, options, mode,
                                  camera, policy, roster, now_ms, color_override) : std::nullopt;
}

}
