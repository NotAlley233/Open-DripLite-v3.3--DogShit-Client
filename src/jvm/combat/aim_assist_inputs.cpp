#include "aim_assist_inputs.hpp"

#include "../../modules/visual/trajectories.hpp"
#include "../../modules/utility/anti_bot.hpp"
#include "../visual/radar_colors.hpp"
#include "../settings/friends_target.hpp"
#include "../mouse_controls.hpp"
#include "../world_entities.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {
namespace {

using namespace world_entities;

bool finite_position(const TrajectoryPosition& position) {
    return std::all_of(position.begin(), position.end(), [](double value) { return std::isfinite(value); });
}

bool read_current_position(JNIEnv* env, EntitySample& sample, const Coordinates& coordinates, jmethodID eye,
                           TrajectoryPosition& position, float& eye_height) {
    const auto x = sample.current_axis(env, coordinates, 0);
    const auto y = x ? sample.current_axis(env, coordinates, 1) : std::nullopt;
    const auto height = y ? sample.eye_height(env, eye) : std::nullopt;
    const auto z = height ? sample.current_axis(env, coordinates, 2) : std::nullopt;
    if (!z) {
        return false;
    }
    position = {*x, *y, *z};
    eye_height = *height;
    return true;
}

std::optional<TrajectoryPosition> read_interpolated_target(JNIEnv* env, EntitySample& target,
                                                           const Coordinates& coordinates, jmethodID eye,
                                                           float partial) {
    const auto x = target.interpolated_axis(env, coordinates, partial, 0);
    const auto y = x ? target.interpolated_axis(env, coordinates, partial, 1) : std::nullopt;
    const auto height = y ? target.eye_height(env, eye) : std::nullopt;
    const auto z = height ? target.interpolated_axis(env, coordinates, partial, 2) : std::nullopt;
    if (!z) {
        return std::nullopt;
    }
    const TrajectoryPosition point{*x, *y + *height, *z};
    return finite_position(point) ? std::optional(point) : std::nullopt;
}

std::optional<TrajectoryPosition> read_nearest_box_point(JNIEnv* env, bool legacy, jclass entity_type, EntitySample& entity,
                                                         const TrajectoryPosition& origin) {
    const auto field = get_field(env, entity_type, legacy ? "f" : "aC", legacy ? "Laug;" : "Lfaw;");
    const auto box = field ? entity.bounding_box(env, field).value_or(nullptr) : nullptr;
    const auto box_type = box ? checked_jni(env, env->GetObjectClass(box)) : nullptr;
    CoordinateFields minimum_fields, maximum_fields;
    if (!box_type || !bind_axes(env, box_type, {"a", "b", "c"}, minimum_fields) ||
        !bind_axes(env, box_type, {"d", "e", "f"}, maximum_fields)) {
        return std::nullopt;
    }
    TrajectoryPosition point;
    for (std::size_t axis = 0; axis < point.size(); ++axis) {
        const auto minimum = entity.box_coordinate(env, box, minimum_fields[axis], axis, false);
        const auto maximum = minimum ? entity.box_coordinate(env, box, maximum_fields[axis], axis, true) : std::nullopt;
        if (!maximum || !std::isfinite(*minimum) || !std::isfinite(*maximum) || *minimum > *maximum) {
            return std::nullopt;
        }
        point[axis] = std::clamp(origin[axis], *minimum, *maximum);
    }
    return point;
}

std::optional<bool> read_held_weapon(JNIEnv* env, const JniClassLookup& lookup, bool legacy,
                                     jclass living, jobject player, bool allow_axe) {
    const auto main_hand = get_method(env, living, legacy ? "bA" : "eZ", legacy ? "()Lzx;" : "()Lcwq;");
    if (!main_hand) {
        return std::nullopt;
    }
    const auto stack = env->CallObjectMethod(player, main_hand);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!stack) {
        return false;
    }
    const auto stack_type = checked_jni(env, env->GetObjectClass(stack));
    const auto get_item = stack_type ? get_method(env, stack_type, legacy ? "b" : "h",
                                                  legacy ? "()Lzw;" : "()Lcwm;") : nullptr;
    if (!get_item) {
        return std::nullopt;
    }
    const auto item = env->CallObjectMethod(stack, get_item);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!item) {
        return false;
    }
    const char* types[]{legacy ? "aay" : "cye", legacy ? nullptr : "cyj", legacy ? nullptr : "cxc",
                        allow_axe ? (legacy ? "yl" : "cus") : nullptr};
    for (const auto* name : types) {
        if (name) {
            const auto type = lookup.find(name);
            if (!type) {
                return std::nullopt;
            }
            if (env->IsInstanceOf(item, type)) {
                return true;
            }
        }
    }
    return false;
}

using CandidateResult = AssociationCandidateResult;

struct CandidateReader {
    JNIEnv* env;
    GameVersion version;
    jclass client_type;
    WorldEntityFrame& entities;
    EntitySample& local;
    const TrackedAssociationOptions& options;
    const OpenDripJvmHudRadarPolicyV1& policy;
    const HudRadarRoster* roster;
    const HudPlayerExclusions* exclusions;
    float partial;
    const ViewOverride* view;

    jclass entity_type = nullptr;
    jfieldID id = nullptr, mounted = nullptr, yaw = nullptr, pitch = nullptr;
    EntityVitality vitality{};
    jmethodID eye = nullptr, invisible = nullptr, invisible_to_player = nullptr, can_see = nullptr;
    Coordinates coordinates{};
    HudRadarColors colors{};
    bool bound = false;

    EntityGroup group() const noexcept {
        return options.target_mode == 0 ? EntityGroup::players : EntityGroup::living;
    }

    bool bind() {
        if (bound) {
            return true;
        }
        const JniClassLookup lookup(env, client_type);
        const bool legacy = version == GameVersion::legacy;
        entity_type = lookup.find(entity_profile(version).entity_type);
        const auto living = lookup.find(legacy ? "pr" : "bvi");
        if (!entity_type || !living || !vitality.bind(env, version, entity_type, living)) {
            return false;
        }
        id = get_field(env, entity_type, legacy ? "c" : "p", "I");
        yaw = get_field(env, entity_type, legacy ? "y" : "aA", "F");
        pitch = get_field(env, entity_type, legacy ? "z" : "aB", "F");
        eye = get_method(env, entity_type, legacy ? "aS" : "cS", "()F");
        if (!options.allow_invisible) {
            if (options.target_mode != 0) {
                invisible = get_method(env, entity_type, legacy ? "ax" : "cp", "()Z");
                if (!invisible) {
                    return false;
                }
            }
            if (options.target_mode != 1) {
                invisible_to_player = get_method(env, entity_type, legacy ? "f" : "d", legacy ? "(Lwn;)Z" : "(Lcoy;)Z");
                if (!invisible_to_player) {
                    return false;
                }
            }
        }
        if (options.require_line_of_sight) {
            can_see = get_method(env, living, legacy ? "t" : "E", legacy ? "(Lpk;)Z" : "(Lbum;)Z");
            if (!can_see) {
                return false;
            }
        }
        const bool team_identity = options.exclude_teammates && policy.match_team_object;
        const bool team_prefix = options.exclude_teammates && policy.match_team_prefix;
        bound = id && yaw && pitch && eye &&
                coordinates.bind_current(env, lookup, entity_type, entity_profile(version)) &&
                (!(team_identity || team_prefix || roster || exclusions) ||
                 colors.bind(env, lookup, version, entity_type, false, team_identity, team_prefix, false,
                             roster || exclusions));
        return bound;
    }

    std::optional<bool> visible(EntitySample& sample, bool player) {
        if (options.allow_invisible) {
            return true;
        }
        const auto hidden = sample.flag(player ? EntityFlag::invisible_to_local : EntityFlag::invisible, [&] {
            const bool value = player ? env->CallBooleanMethod(sample.entity, invisible_to_player, local.entity)
                                      : env->CallBooleanMethod(sample.entity, invisible);
            return clear_jni_error(env) ? std::nullopt : std::optional(value);
        });
        return hidden ? std::optional(!*hidden) : std::nullopt;
    }

    std::optional<bool> allowed_player(EntitySample& sample) {
        const auto target = sample.entity;
        if (options.exclude_teammates && (policy.match_team_object || policy.match_team_prefix)) {
            const auto teammate = sample.flag(EntityFlag::teammate, [&] {
                return colors.same_team(env, local.entity, target, policy.match_team_object, policy.match_team_prefix);
            });
            if (!teammate || *teammate) {
                return teammate ? std::optional(false) : std::nullopt;
            }
        }
        if (roster) {
            const auto member = colors.roster_member(env, sample, *roster);
            if (!member || *member) {
                return member ? std::optional(false) : std::nullopt;
            }
        }
        if (exclusions) {
            const auto member = colors.classified(env, sample, *exclusions);
            return member ? std::optional(!*member) : std::nullopt;
        }
        return true;
    }

    std::optional<bool> line_of_sight(jobject target) const {
        if (!can_see) {
            return true;
        }
        const bool value = env->CallBooleanMethod(local.entity, can_see, target);
        return clear_jni_error(env) ? std::nullopt : std::optional(value);
    }

    bool pose(EntitySample& sample, TrackedAssociationPose& result) const {
        return read_current_position(env, sample, coordinates, eye, result.position, result.eye_height) &&
               finite_position(result.position) && std::isfinite(result.eye_height);
    }

    std::optional<CandidateResult> check(EntitySample& sample) {
        if (env->IsSameObject(sample.entity, local.entity)) {
            return CandidateResult::excluded;
        }
        const auto unavailable = sample.unavailable(env, vitality);
        if (!unavailable || *unavailable) {
            return unavailable ? std::optional(CandidateResult::dead) : std::nullopt;
        }
        const bool player = sample.in_group(EntityGroup::players);
        if (options.target_mode == static_cast<std::int32_t>(player)) {
            return CandidateResult::excluded;
        }
        const auto seen = visible(sample, player);
        if (!seen || !*seen) {
            return seen ? std::optional(CandidateResult::excluded) : std::nullopt;
        }
        if (player) {
            const auto admitted = allowed_player(sample);
            if (!admitted || !*admitted) {
                return admitted ? std::optional(CandidateResult::excluded) : std::nullopt;
            }
        }
        const auto first_sight = line_of_sight(sample.entity);
        if (!first_sight || !*first_sight) {
            return first_sight ? std::optional(CandidateResult::obscured) : std::nullopt;
        }
        TrackedAssociationPose local_pose, target_pose;
        if (!pose(local, local_pose) || !pose(sample, target_pose)) {
            return std::nullopt;
        }
        const auto delta = association_eye_delta(local_pose, target_pose);
        if (!association_in_range(options, delta)) {
            return CandidateResult::outside_limits;
        }
        auto local_yaw = local.yaw(env, yaw);
        auto local_pitch = local_yaw ? local.pitch(env, pitch) : std::nullopt;
        if (!local_pitch || !std::isfinite(*local_yaw) || !std::isfinite(*local_pitch)) {
            return std::nullopt;
        }
        if (view) {
            const auto physical = view->physical();
            local_yaw = physical.yaw;
            local_pitch = physical.pitch;
        }
        if (!association_in_angle(options, delta, *local_yaw, *local_pitch)) {
            return CandidateResult::outside_limits;
        }
        const auto second_sight = line_of_sight(sample.entity);
        return second_sight ? std::optional(*second_sight ? CandidateResult::accepted : CandidateResult::obscured)
                            : std::nullopt;
    }

    std::optional<CandidateResult> retained(std::int32_t retained_id) {
        if (!bind()) {
            return std::nullopt;
        }
        std::optional<CandidateResult> result;
        const bool complete = entities.visit(env, [&](EntitySample& sample) {
            const auto candidate_id = sample.id(env, id);
            if (!candidate_id) {
                return false;
            }
            if (*candidate_id != retained_id) {
                return true;
            }
            result = check(sample);
            return false;
        }, group());
        return complete ? std::optional(CandidateResult::missing) : result;
    }

    bool select(std::optional<std::int32_t>& selected) {
        TrackedAssociationPose first_pose;
        if (!bind() || !pose(local, first_pose) || !local.yaw(env, yaw)) {
            return false;
        }
        const bool legacy = version == GameVersion::legacy;
        mounted = get_field(env, entity_type, legacy ? "m" : "r", legacy ? "Lpk;" : "Lbum;");
        const auto vehicle = mounted ? local.vehicle(env, mounted) : std::nullopt;
        if (!vehicle) {
            return false;
        }
        auto origin = first_pose.position;
        origin[1] += first_pose.eye_height;
        const int point_mode = options.turn ? options.turn->point_mode : 0;
        std::optional<Coordinates> interpolation;
        float nearest_squared = options.range * options.range;
        return entities.visit(env, [&](EntitySample& sample) {
            const auto result = check(sample);
            if (!result) {
                return false;
            }
            if (*result != CandidateResult::accepted || (*vehicle && env->IsSameObject(*vehicle, sample.entity))) {
                return true;
            }
            TrackedAssociationPose target_pose;
            if (!pose(sample, target_pose)) {
                return false;
            }
            const auto distance_squared = association_rank(association_eye_delta(first_pose, target_pose));
            if (distance_squared > nearest_squared) {
                return true;
            }
            if (point_mode == 1) {
                read_nearest_box_point(env, legacy, entity_type, sample, origin);
            } else {
                if (!interpolation) {
                    Coordinates fields;
                    const JniClassLookup lookup(env, client_type);
                    if (fields.bind(env, lookup, entity_type, entity_profile(version))) {
                        interpolation = fields;
                    }
                }
                if (interpolation) {
                    read_interpolated_target(env, sample, *interpolation, eye, partial);
                }
            }
            selected = sample.id(env, id);
            nearest_squared = static_cast<float>(distance_squared);
            return selected.has_value();
        }, group());
    }
};

}

std::optional<bool> read_association_weapon(JNIEnv* env, GameVersion version, jclass client_type, jobject player,
                                            bool allow_axe) {
    const LocalFrame locals(env);
    const auto type = locals ? checked_jni(env, env->GetObjectClass(player)) : nullptr;
    return type ? read_held_weapon(env, JniClassLookup(env, client_type), version == GameVersion::legacy,
                                   type, player, allow_axe) : std::nullopt;
}

void run_tracked_association_phase6(JNIEnv* env, GameVersion version, jclass client_type,
                                   const TrackedAssociationHostSnapshot& host,
                                   WorldEntityFrame& entities, const TrackedAssociationOptions& options,
                                   const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster,
                                   const HudPlayerExclusions* exclusions, const TrackedAssociationFrame& frame,
                                   const std::function<bool()>& attack_active, float partial, const ViewOverride* view,
                                   TrackedAssociation& state) {
    const LocalFrame refs(env, 40);
    if (!refs || !host.local_player) {
        state.deactivate();
        return;
    }
    auto& local = *host.local_player;
    const auto* members = options.exclude_listed ? &roster.members : nullptr;
    if (exclusions && exclusions->empty()) {
        exclusions = nullptr;
    }
    CandidateReader candidates{env, version, client_type, entities, local, options, policy, members, exclusions,
                               partial, view};
    state.phase6(options, frame, {
        [&] { return local.counter(EntityCounter::age, [&] { return read_entity_age(env, version, local.entity); }); },
        attack_active,
        [&] { return read_association_weapon(env, version, client_type, local.entity, options.allow_axe); },
        [&] {
            const auto hit = radar_crosshair_type(env, version, client_type, host.client);
            return hit ? std::optional(*hit == 1) : std::nullopt;
        },
        [&](std::int32_t id) { return candidates.retained(id); },
        [&]() -> std::optional<float> {
            if (!host.settings) {
                return std::nullopt;
            }
            MouseSensitivityCache uncached;
            auto& cache = host.sensitivity ? *host.sensitivity : uncached;
            return cache.read(env, version, host.settings);
        },
        [&](std::optional<std::int32_t>& target) { return candidates.select(target); },
    });
}

EntitySample* read_tracked_association_turn_target(JNIEnv* env, GameVersion version, jclass client_type,
                                                  WorldEntityFrame& entities, int32_t target_mode, int32_t candidate_id) {
    const LocalFrame refs(env, 4);
    const JniClassLookup lookup(env, client_type);
    const auto entity = refs ? lookup.find(entity_profile(version).entity_type) : nullptr;
    const auto id = entity ? get_field(env, entity, version == GameVersion::legacy ? "c" : "p", "I") : nullptr;
    if (!id) {
        return nullptr;
    }
    return entities.find_by_id(env, id, candidate_id, target_mode == 0 ? EntityGroup::players : EntityGroup::living);
}

std::optional<TrackedAssociationTurnInput> read_tracked_association_turn_inputs(
    JNIEnv* env, GameVersion version, jclass client_type, EntitySample& local, EntitySample& target,
    int32_t point_mode, float partial) {
    const LocalFrame refs(env, 16);
    if (!refs) {
        return std::nullopt;
    }
    const JniClassLookup lookup(env, client_type);
    const bool legacy = version == GameVersion::legacy;
    const auto& profile = entity_profile(version);
    const auto entity = lookup.find(profile.entity_type);
    const auto living = lookup.find(legacy ? "pr" : "bvi");
    EntityVitality vitality;
    if (!vitality.bind(env, version, entity, living)) {
        return std::nullopt;
    }
    const auto unavailable = target.unavailable(env, vitality);
    if (!unavailable) {
        return std::nullopt;
    }
    if (*unavailable) {
        return TrackedAssociationTurnInput{};
    }
    Coordinates coordinates;
    TrajectoryPosition origin;
    if (!std::isfinite(partial) || !coordinates.bind(env, lookup, entity, profile) ||
        !local.interpolated(env, coordinates, partial, origin)) {
        return std::nullopt;
    }
    const auto eye = get_method(env, entity, legacy ? "aS" : "cS", "()F");
    const auto height = eye ? local.eye_height(env, eye) : std::nullopt;
    if (!height) {
        return std::nullopt;
    }
    origin[1] += *height;
    if (!finite_position(origin)) {
        return std::nullopt;
    }
    const auto yaw_field = get_field(env, entity, legacy ? "y" : "aA", "F");
    const auto pitch_field = get_field(env, entity, legacy ? "z" : "aB", "F");
    const auto yaw = yaw_field ? local.yaw(env, yaw_field) : std::nullopt;
    const auto pitch = yaw && pitch_field ? local.pitch(env, pitch_field) : std::nullopt;
    if (!pitch || !std::isfinite(*yaw) || !std::isfinite(*pitch)) {
        return std::nullopt;
    }
    const auto point = point_mode == 1 ? read_nearest_box_point(env, legacy, entity, target, origin)
                                     : read_interpolated_target(env, target, coordinates, eye, partial);
    return point ? std::optional(TrackedAssociationTurnInput{TrackedAssociationTurnSample{origin, *point, *yaw, *pitch}})
                 : std::nullopt;
}

namespace {

bool submit_association_turn(JNIEnv* env, GameVersion version, jobject player, float x, float y) {
    if (std::isnan(x) || std::isnan(y)) {
        return false;
    }
    const LocalFrame refs(env);
    const auto entity = refs ? checked_jni(env, env->GetObjectClass(player)) : nullptr;
    if (!entity) {
        return false;
    }
    if (const auto turn = bind_entity_turn(env, version, entity)) {
        return call_entity_turn(env, version, player, turn, x, y);
    }
    const bool legacy = version == GameVersion::legacy;
    const float delta = x * 0.15f;
    const auto add_angle = [&](const char* name, bool clamp_pitch) {
        const auto field = get_field(env, entity, name, "F");
        if (!field) {
            return false;
        }
        const float angle = env->GetFloatField(player, field) + delta;
        if (clear_jni_error(env) || std::isnan(angle)) {
            return false;
        }
        env->SetFloatField(player, field, clamp_pitch ? std::clamp(angle, -90.0f, 90.0f) : angle);
        return !clear_jni_error(env);
    };
    const bool yaw = add_angle(legacy ? "y" : "aA", false);
    const bool pitch = add_angle(legacy ? "z" : "aB", true);
    return yaw || pitch;
}

}

bool apply_tracked_association_entity_turn(JNIEnv* env, GameVersion version, jobject player, float x, float y,
                                           ViewOverride* view) {
    if (!submit_association_turn(env, version, player, x, y)) {
        return false;
    }
    if (view) {
        view->add_physical_turn(x, y);
    }
    return true;
}

}
