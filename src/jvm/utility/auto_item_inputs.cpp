#include "auto_item_inputs.hpp"

#include "../visual/radar_colors.hpp"
#include "../world_entities.hpp"

#include <algorithm>
#include <vector>

namespace opendrip {
namespace {

using namespace world_entities;

constexpr int32_t last_hotbar_slot = 8;

struct AxeProfile {
    const char* player;
    const char* living;
    const char* blocking;
    const char* yaw;
    const char* inventory;
    const char* inventory_descriptor;
    const char* inventory_field;
    const char* selected;
    const char* slot_descriptor;
    const char* stack;
    const char* item;
    const char* item_descriptor;
    const char* axe;
};

constexpr AxeProfile legacy_profile{
    "wn", "pr", "bW", "y", "wm", "Lwm;", "bi", "c", "(I)Lzx;", "zx", "b", "()Lzw;", "yl"};
constexpr AxeProfile modern_profile{
    "coy", "bvi", "fG", "aA", "cox", "Lcox;", "g", "j", "(I)Lcwq;", "cwq", "h", "()Lcwm;", "cus"};

class PlayerSnapshot {
public:
    bool read(JNIEnv* env, const JniClassLookup& lookup, GameVersion version, const AxeProfile& profile,
              jclass entity_type, jclass living_type, WorldEntityFrame& entities, jobject player,
              BlockingAxeFrame& frame) {
        Coordinates coordinates;
        EntityVitality vitality;
        const auto yaw = get_field(env, entity_type, profile.yaw, "F");
        if (!yaw || !vitality.bind(env, version, entity_type, living_type) ||
            !coordinates.bind_current(env, lookup, entity_type, entity_profile(version)) ||
            !coordinates.current(env, player, frame.position)) {
            return false;
        }
        frame.yaw = env->GetFloatField(player, yaw);
        if (clear_jni_error(env)) {
            return false;
        }

        return entities.visit(env, [&](EntitySample& sample) {
            const auto unavailable = sample.unavailable(env, vitality);
            if (!unavailable) {
                return false;
            }
            if (*unavailable || env->IsSameObject(sample.entity, player)) {
                return true;
            }
            BlockingAxeCandidate candidate;
            if (!sample.current(env, coordinates, candidate.position)) {
                return false;
            }
            retained_.push_back(sample.entity);
            frame.players.push_back(candidate);
            return true;
        }, EntityGroup::players);
    }

    jobject at(std::size_t index) const {
        return retained_[index];
    }

private:
    std::vector<jobject> retained_;
};

std::optional<bool> target_allowed(JNIEnv* env, const JniClassLookup& lookup, GameVersion version,
                                   jclass entity_type, jobject player, jobject target,
                                   const BlockingAxeOptions& options, const OpenDripJvmHudRadarPolicyV1& policy,
                                   const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions) {
    const bool team_identity = options.exclude_teammates && policy.match_team_object;
    const bool team_prefix = options.exclude_teammates && policy.match_team_prefix;
    const bool classify = options.exclude_classified && exclusions;
    HudRadarColors colors;
    if (!colors.bind(env, lookup, version, entity_type, false, team_identity, team_prefix, false,
                     options.exclude_listed || classify)) {
        return std::nullopt;
    }
    if (options.exclude_listed) {
        const auto membership = colors.memberships(env, target, &roster.members, nullptr);
        if (!membership) {
            return std::nullopt;
        }
        if (membership->listed) {
            return false;
        }
    }
    const auto team = colors.same_team(env, player, target, team_identity, team_prefix);
    if (!team) {
        return std::nullopt;
    }
    if (*team) {
        return false;
    }
    if (classify) {
        const auto membership = colors.memberships(env, target, nullptr, exclusions);
        if (!membership) {
            return std::nullopt;
        }
        return !membership->excluded;
    }
    return true;
}

std::optional<int32_t> find_hotbar_axe(JNIEnv* env, const JniClassLookup& lookup, const AxeProfile& profile,
                                       jclass inventory_type, jobject inventory) {
    const auto stack_type = lookup.find(profile.stack);
    const auto axe_type = lookup.find(profile.axe);
    const auto slot_at = get_method(env, inventory_type, "a", profile.slot_descriptor);
    const auto stack_item = stack_type ? get_method(env, stack_type, profile.item, profile.item_descriptor) : nullptr;
    if (!axe_type || !slot_at || !stack_item) {
        return std::nullopt;
    }

    for (jint slot = 0; slot <= last_hotbar_slot; ++slot) {
        const LocalFrame refs(env, 2);
        if (!refs) {
            return std::nullopt;
        }
        const auto stack = env->CallObjectMethod(inventory, slot_at, slot);
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        if (!stack) {
            continue;
        }
        const auto item = env->CallObjectMethod(stack, stack_item);
        if (clear_jni_error(env)) {
            return std::nullopt;
        }
        if (item && env->IsInstanceOf(item, axe_type)) {
            return slot;
        }
    }
    return blocking_axe_no_slot;
}

}

std::optional<BlockingAxeInput> read_blocking_axe(
    JNIEnv* env, GameVersion version, jclass client_type, WorldEntityFrame& entities, jobject player,
    const BlockingAxeOptions& options, const OpenDripJvmHudRadarPolicyV1& policy,
    const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions) {
    if (!env || !client_type || !player || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const bool legacy = version == GameVersion::legacy;
    const auto& profile = legacy ? legacy_profile : modern_profile;
    const JniClassLookup lookup(env, client_type);
    const auto player_type = lookup.find(profile.player);
    const auto living_type = lookup.find(profile.living);
    const auto entity_type = lookup.find(entity_profile(version).entity_type);
    const auto inventory_type = lookup.find(profile.inventory);
    if (!player_type || !living_type || !entity_type || !inventory_type ||
        !env->IsInstanceOf(player, player_type)) {
        return std::nullopt;
    }

    const auto inventory_field = get_field(env, player_type, profile.inventory_field, profile.inventory_descriptor);
    const auto inventory = inventory_field ? checked_jni(env, env->GetObjectField(player, inventory_field)) : nullptr;
    const auto selected = get_field(env, inventory_type, profile.selected, "I");
    if (!inventory || !selected) {
        return std::nullopt;
    }
    const auto slot = env->GetIntField(inventory, selected);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    BlockingAxeInput result{inventory, selected, slot, blocking_axe_restore};
    BlockingAxeFrame frame;
    PlayerSnapshot snapshot;
    if (!snapshot.read(env, lookup, version, profile, entity_type, living_type, entities, player, frame)) {
        return std::nullopt;
    }
    const auto target_index = select_blocking_axe_target(frame);
    if (!target_index) {
        return result;
    }
    const auto target = snapshot.at(*target_index);
    const auto blocking = get_method(env, legacy ? player_type : living_type, profile.blocking, "()Z");
    if (!target || !blocking) {
        return std::nullopt;
    }

    const bool is_blocking = env->CallBooleanMethod(target, blocking) == JNI_TRUE;
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!is_blocking) {
        return result;
    }
    const auto allowed = target_allowed(env, lookup, version, entity_type, player, target,
                                       options, policy, roster, exclusions);
    if (!allowed) {
        return std::nullopt;
    }
    if (!*allowed) {
        return result;
    }
    const auto axe = find_hotbar_axe(env, lookup, profile, inventory_type, inventory);
    if (!axe) {
        return std::nullopt;
    }
    result.decision = *axe;
    return result;
}

bool write_blocking_axe_slot(JNIEnv* env, const BlockingAxeInput& input, int32_t slot) {
    if (!env || !input.inventory || !input.selected || env->ExceptionCheck()) {
        return false;
    }
    env->SetIntField(input.inventory, input.selected, std::clamp(slot, int32_t{0}, last_hotbar_slot));
    return !clear_jni_error(env);
}

}
