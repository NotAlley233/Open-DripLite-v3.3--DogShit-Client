#include "player_esp_skeleton_inputs.hpp"

#include "fireballs_camera.hpp"
#include "name_tags_armor_inputs.hpp"

#include "radar_colors.hpp"
#include "../player_inventory.hpp"
#include "../world_entities.hpp"
#include "../../modules/utility/anti_bot.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace opendrip {

namespace {

using namespace world_entities;
using Position = std::array<double, 3>;

struct SkeletonProfile {
    const char* living_type;
    const char* player_type;
    const char* maximum_health;
    const char* absorption;
    const char* sneaking;
    const char* invisible_to;
    const char* invisible_to_descriptor;
    const char* body_yaw;
    const char* previous_body_yaw;
    const char* swing_progress;
    const char* previous_swing_progress;
    const char* walk_position;
    const char* walk_speed;
    const char* previous_walk_speed;
    const char* yaw;
    const char* previous_yaw;
    const char* pitch;
    const char* previous_pitch;
    const char* age;
};

constexpr SkeletonProfile legacy_profile{
    "pr", "wn", "bu", "bN", "av", "f", "(Lwn;)Z", "aI", "aJ", "az", "ay", "aC", "aB", "aA",
    "y", "A", "z", "B", "W"};
constexpr SkeletonProfile modern_profile{
    "bvi", "coy", "eS", "fw", "ci", "d", "(Lcoy;)Z", "aX", "aY", "aR", "aQ", "c", "b", "a",
    "aA", "N", "aB", "O", "af"};

struct HeldStacks {
    jobject main_item;
    PlayerInventoryView inventory;
};

class HeldItems {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup, jclass living_type, jclass player_type, bool legacy) {
        bow_type_ = lookup.find(legacy ? "yt" : "cva");
        remaining_ = get_method(env, legacy ? player_type : living_type, legacy ? "bR" : "fC", "()I");
        return bow_type_ && remaining_;
    }

    std::optional<HeldStacks> capture(JNIEnv* env, GameVersion version, jclass client_type,
                                      EntitySample& sample) const {
        const auto inventory = PlayerInventoryView::read(env, version, client_type, sample);
        const auto main = inventory ? inventory->selected_stack() : std::nullopt;
        if (!main || !inventory->offhand_stack()) {
            return std::nullopt;
        }
        return HeldStacks{main->item, *inventory};
    }

    bool read_flags(JNIEnv* env, EntitySample& sample, const HeldStacks& held, PlayerSkeletonRecord& record) const {
        const auto left = held.inventory.offhand_has_item();
        if (!left) {
            return false;
        }
        record.left_hand_holding_item = *left;
        record.right_hand_holding_item = held.main_item != nullptr;
        if (held.main_item && env->IsInstanceOf(held.main_item, bow_type_)) {
            const auto remaining = sample.counter(EntityCounter::remaining_use_ticks, [&] {
                const auto ticks = env->CallIntMethod(sample.entity, remaining_);
                return clear_jni_error(env) ? std::nullopt : std::optional{ticks};
            });
            if (!remaining) {
                return false;
            }
            record.aiming_bow = *remaining > 0;
        }
        return true;
    }

private:
    jclass bow_type_ = nullptr;
    jmethodID remaining_ = nullptr;
};

class PlayerBinding {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup, jclass entity_type, GameVersion version) {
        const bool legacy = version == GameVersion::legacy;
        const auto& profile = legacy ? legacy_profile : modern_profile;
        player_type_ = lookup.find(profile.player_type);
        const auto living_type = lookup.find(profile.living_type);
        if (!player_type_ || !living_type) {
            return false;
        }
        auto walk_type = living_type;
        if (!legacy) {
            walk_object_ = get_field(env, living_type, "aT", "Lbwj;");
            walk_type = lookup.find("bwj");
            if (!walk_object_ || !walk_type) {
                return false;
            }
        }
        if (!vitality_.bind(env, version, entity_type, living_type)) {
            return false;
        }
        maximum_health_ = get_method(env, living_type, profile.maximum_health, "()F");
        absorption_ = get_method(env, living_type, profile.absorption, "()F");
        sneaking_ = get_method(env, entity_type, profile.sneaking, "()Z");
        invisible_to_ = get_method(env, entity_type, profile.invisible_to, profile.invisible_to_descriptor);
        body_yaw_ = get_field(env, living_type, profile.body_yaw, "F");
        previous_body_yaw_ = get_field(env, living_type, profile.previous_body_yaw, "F");
        swing_progress_ = get_field(env, living_type, profile.swing_progress, "F");
        previous_swing_progress_ = get_field(env, living_type, profile.previous_swing_progress, "F");
        yaw_ = get_field(env, entity_type, profile.yaw, "F");
        previous_yaw_ = get_field(env, entity_type, profile.previous_yaw, "F");
        pitch_ = get_field(env, entity_type, profile.pitch, "F");
        previous_pitch_ = get_field(env, entity_type, profile.previous_pitch, "F");
        age_ = get_field(env, entity_type, profile.age, "I");
        walk_position_ = get_field(env, walk_type, profile.walk_position, "F");
        walk_speed_ = get_field(env, walk_type, profile.walk_speed, "F");
        previous_walk_speed_ = get_field(env, walk_type, profile.previous_walk_speed, "F");
        return sneaking_ && invisible_to_ && body_yaw_ &&
               previous_body_yaw_ && swing_progress_ && previous_swing_progress_ &&
               yaw_ && previous_yaw_ && pitch_ && previous_pitch_ && age_ &&
               walk_position_ && walk_speed_ && previous_walk_speed_ &&
               held_items_.bind(env, lookup, living_type, player_type_, legacy);
    }

    bool is_player(JNIEnv* env, jobject entity) const {
        return env->IsInstanceOf(entity, player_type_) == JNI_TRUE;
    }

    std::optional<bool> unavailable(JNIEnv* env, EntitySample& sample) const {
        return sample.unavailable(env, vitality_);
    }

    std::optional<PlayerHealth> read_health(JNIEnv* env, EntitySample& sample) const {
        const auto absorption = sample.absorption(env, absorption_);
        if (!absorption) {
            return std::nullopt;
        }
        const auto current = sample.health(env, vitality_);
        if (!current) {
            return std::nullopt;
        }
        const auto maximum = sample.maximum_health(env, maximum_health_);
        if (!maximum) {
            return std::nullopt;
        }
        return PlayerHealth{std::min(*current, *maximum), *maximum, *absorption};
    }

    std::optional<HeldStacks> capture_held(JNIEnv* env, GameVersion version, jclass client_type,
                                           EntitySample& sample) const {
        return held_items_.capture(env, version, client_type, sample);
    }

    bool read_pose(JNIEnv* env, EntitySample& sample, const HeldStacks& held, PlayerSkeletonRecord& record) const {
        const auto entity = sample.entity;
        if (!read_float(env, entity, body_yaw_, record.body_yaw) ||
            !read_float(env, entity, previous_body_yaw_, record.previous_body_yaw) ||
            !read_float(env, entity, swing_progress_, record.swing_progress) ||
            !read_float(env, entity, previous_swing_progress_, record.previous_swing_progress)) {
            return false;
        }
        const auto walk = walk_object_ ? env->GetObjectField(entity, walk_object_) : entity;
        if (clear_jni_error(env)) {
            return false;
        }
        if (walk && (!read_float(env, walk, walk_position_, record.walk_position) ||
                     !read_float(env, walk, walk_speed_, record.walk_speed) ||
                     !read_float(env, walk, previous_walk_speed_, record.previous_walk_speed))) {
            return false;
        }
        if (!read_float(env, entity, yaw_, record.yaw) ||
            !read_float(env, entity, previous_yaw_, record.previous_yaw) ||
            !read_float(env, entity, pitch_, record.pitch) ||
            !read_float(env, entity, previous_pitch_, record.previous_pitch)) {
            return false;
        }
        const auto crouching = sample.sneaking(env, sneaking_);
        if (!crouching || !held_items_.read_flags(env, sample, held, record)) {
            return false;
        }
        record.sneaking = *crouching;
        record.ticks_existed = env->GetIntField(entity, age_);
        return !clear_jni_error(env);
    }

    std::optional<bool> invisible_to(JNIEnv* env, world_entities::EntitySample& sample, jobject player) const {
        return sample.flag(world_entities::EntityFlag::invisible_to_local, [&] {
            const bool invisible = env->CallBooleanMethod(sample.entity, invisible_to_, player) == JNI_TRUE;
            return clear_jni_error(env) ? std::nullopt : std::optional{invisible};
        });
    }

private:
    static bool read_float(JNIEnv* env, jobject owner, jfieldID field, float& value) {
        value = env->GetFloatField(owner, field);
        return !clear_jni_error(env);
    }

    jclass player_type_ = nullptr;
    EntityVitality vitality_;
    jmethodID maximum_health_ = nullptr;
    jmethodID absorption_ = nullptr;
    jmethodID sneaking_ = nullptr;
    jmethodID invisible_to_ = nullptr;
    jfieldID body_yaw_ = nullptr;
    jfieldID previous_body_yaw_ = nullptr;
    jfieldID swing_progress_ = nullptr;
    jfieldID previous_swing_progress_ = nullptr;
    jfieldID yaw_ = nullptr;
    jfieldID previous_yaw_ = nullptr;
    jfieldID pitch_ = nullptr;
    jfieldID previous_pitch_ = nullptr;
    jfieldID age_ = nullptr;
    jfieldID walk_object_ = nullptr;
    jfieldID walk_position_ = nullptr;
    jfieldID walk_speed_ = nullptr;
    jfieldID previous_walk_speed_ = nullptr;
    HeldItems held_items_;
};

struct SampledSkeleton {
    PlayerSkeletonRecord record;
    std::optional<PlayerTagInputs> tag;
    PlayerTagEquipment equipment;
};

bool farther_first(const PlayerSkeletonRecord& left, const PlayerSkeletonRecord& right) {
    return left.distance_squared > right.distance_squared ||
           (!std::isnan(left.distance_squared) && std::isnan(right.distance_squared));
}

void finish_primary_records(std::vector<SampledSkeleton>& sampled, bool read_tags, bool read_equipment,
                            PlayerSkeletonInputs& output) {
    std::sort(sampled.begin(), sampled.end(), [](const SampledSkeleton& left, const SampledSkeleton& right) {
        return farther_first(left.record, right.record);
    });
    output.primary.reserve(sampled.size());
    if (read_tags) {
        output.primary_tags.reserve(sampled.size());
    }
    if (read_equipment) {
        output.primary_equipment.reserve(sampled.size());
    }
    for (auto& candidate : sampled) {
        output.primary.push_back(candidate.record);
        if (read_tags) {
            output.primary_tags.push_back(std::move(candidate.tag));
        }
        if (read_equipment) {
            output.primary_equipment.push_back(std::move(candidate.equipment));
        }
    }
}

}

bool read_player_skeleton_inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject world,
                                 world_entities::EntitySample& local_player, jobject camera_entity,
                                 std::optional<WorldViewEndpoints>& view_endpoints, const OpenDripJvmHudRadarPolicyV1& policy,
                                 const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions,
                                 const PlayerSkeletonCaptureOptions& options,
                                 PlayerSkeletonInputs& output, WorldEntityFrame& entities) {
    const auto player = local_player.entity;
    if (!env || !client_type || !world || !player || !camera_entity || env->ExceptionCheck()) {
        return false;
    }
    LocalFrame frame(env, options.read_equipment_held ? 112 : 48);
    if (!frame) {
        return false;
    }
    const JniClassLookup lookup(env, client_type);
    const auto& entity_binding = entity_profile(version);
    const auto entity_type = lookup.find(entity_binding.entity_type);
    const auto* members = roster.members.empty() ? nullptr : &roster.members;
    const auto* active_exclusions = exclusions && !exclusions->empty() ? exclusions : nullptr;
    const bool identity = policy.match_team_object;
    const bool prefix = policy.match_team_prefix;
    Coordinates coordinates;
    PlayerBinding players;
    HudRadarColors colors;
    if (!entity_type || !env->IsInstanceOf(camera_entity, entity_type) ||
        !players.bind(env, lookup, entity_type, version) || !players.is_player(env, player) ||
        !coordinates.bind(env, lookup, entity_type, entity_binding) ||
        !colors.bind(env, lookup, version, entity_type, true, identity, prefix, true,
                     members || active_exclusions)) {
        return false;
    }
    const BodyHeight body_height(env, lookup, entity_type, version == GameVersion::legacy);
    PlayerTagReader tags;
    const bool tags_bound = options.read_tags && tags.bind(env, lookup, version);
    const bool read_equipment = options.read_equipment_armor || options.read_equipment_held;
    PlayerTagArmorReader equipment(version == GameVersion::modern);
    const bool equipment_bound = read_equipment &&
        equipment.bind(env, lookup, world, options.read_equipment_armor, options.read_equipment_held);
    if (!view_endpoints) {
        WorldViewEndpoints endpoints;
        if (!coordinates.previous(env, camera_entity, endpoints.previous) ||
            !coordinates.current(env, camera_entity, endpoints.current)) {
            return false;
        }
        view_endpoints = endpoints;
    }
    const auto& current_camera = view_endpoints->current;
    const auto& previous_camera = view_endpoints->previous;
    Position local;
    if (!local_player.current(env, coordinates, local)) {
        return false;
    }
    PlayerSkeletonInputs next;
    std::vector<SampledSkeleton> primary;
    if (!entities.visit(env, [&](EntitySample& host) {
        // One unreadable player must not discard the whole batch.
        const auto entity = host.entity;
        const auto unavailable = players.unavailable(env, host);
        if (!unavailable) {
            return true;
        }
        if (*unavailable || env->IsSameObject(entity, player)) {
            return true;
        }
        Position current, previous;
        if (!host.current(env, coordinates, current) || !host.previous(env, coordinates, previous)) {
            return true;
        }

        const double dx = local[0] - current[0];
        const double dy = local[1] - current[1];
        const double dz = local[2] - current[2];
        const double distance_squared = dy * dy + dx * dx + dz * dz;
        PlayerSkeletonRecord record;
        record.distance_squared = distance_squared;
        record.scaled_distance_squared = distance_squared * 0.0625;
        if (record.scaled_distance_squared > 16384.0) {
            return true;
        }
        for (std::size_t axis = 0; axis < current.size(); ++axis) {
            record.position[axis] = current[axis] - current_camera[axis];
            record.previous_position[axis] = previous[axis] - previous_camera[axis];
        }

        const auto invisible = players.invisible_to(env, host, player);
        const auto teammate = colors.same_team(env, player, host, identity, prefix);
        if (!invisible || !teammate) {
            return true;
        }
        record.invisible = *invisible;
        record.teammate = *teammate;
        // Stage 2 records both memberships even when they match the same player.
        if (members) {
            const auto membership = colors.roster_member(env, host, *members);
            if (!membership) {
                return true;
            }
            record.roster_match = *membership;
        }
        if (active_exclusions) {
            const auto membership = colors.classified(env, host, *active_exclusions);
            if (!membership) {
                return true;
            }
            record.excluded = *membership;
        }
        const auto id = colors.entity_id(env, host);
        if (!id) {
            return true;
        }
        record.associated = *id == options.associated_id;
        const auto held = players.capture_held(env, version, client_type, host);
        if (!held) {
            return true;
        }
        const auto rgb = colors.color(env, entity);
        if (!rgb) {
            return true;
        }
        record.dynamic_rgb = *rgb;
        const auto height = host.body_height([&] { return body_height.read(env, entity); });
        record.height = height && std::isfinite(*height) ? *height : 0.0f;
        record.health = players.read_health(env, host);

        const bool hidden = (record.roster_match && roster.settings.hide_members) ||
                            (record.teammate && policy.hide_teammates) || (record.excluded && options.hide_excluded);
        std::optional<SampledSkeleton> candidate;
        if (!hidden) {
            auto& staged = candidate.emplace();
            if (tags_bound && height && record.health &&
                !tags.read(env, lookup, host, *height, staged.tag.emplace())) {
                staged.tag.reset();
            }
            if (equipment_bound) {
                staged.equipment = equipment.read(env, lookup, client_type, world, host);
            }
        }
        if (!players.read_pose(env, host, *held, record)) {
            return true;
        }
        if (candidate) {
            candidate->record = record;
            primary.push_back(std::move(*candidate));
        }
        next.alternate.push_back(record);
        return true;
    }, EntityGroup::players)) {
        return false;
    }

    finish_primary_records(primary, options.read_tags, read_equipment, next);
    std::sort(next.alternate.begin(), next.alternate.end(), farther_first);
    output = std::move(next);
    return true;
}

}
