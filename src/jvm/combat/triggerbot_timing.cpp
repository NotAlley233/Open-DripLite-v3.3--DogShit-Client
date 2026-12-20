#include "triggerbot_timing.hpp"

#include "../settings/friends_target.hpp"
#include "aim_assist_inputs.hpp"
#include "../world_entities.hpp"

#include <cmath>

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;

std::optional<float> cooldown(JNIEnv* env, jclass player_type, jobject player, bool legacy, bool fixed) {
    if (!legacy) {
        const auto progress = get_method(env, player_type, "H", "(F)F");
        if (!progress) {
            return 1.0f;
        }
        const float value = env->CallFloatMethod(player, progress, 0.0);
        return clear_jni_error(env) ? std::nullopt : std::optional(value);
    }
    if (fixed) {
        return 1.0f;
    }
    const auto age = get_field(env, player_type, "W", "I");
    const auto origin = get_field(env, player_type, "bl", "I");
    if (!age || !origin) {
        return std::nullopt;
    }
    const auto now = env->GetIntField(player, age);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    const auto last = env->GetIntField(player, origin);
    constexpr int64_t wrap = int64_t{1} << 32;
    const uint32_t delta = static_cast<uint32_t>(now) - static_cast<uint32_t>(last);
    const auto signed_delta = delta < wrap / 2 ? delta : delta - wrap;
    return clear_jni_error(env) ? std::nullopt : std::optional(static_cast<float>(signed_delta) / 10.0f);
}

bool read_motion(JNIEnv* env, jclass type, jobject player, bool legacy, const SecondaryAssociationPolicy& policy,
                 SecondaryAssociationReadiness& frame) {
    const bool require_ground = policy.require_falling || policy.wait_for_descent;
    const auto ground = get_field(env, type, legacy ? "C" : "aD", "Z");
    if (!ground && require_ground) {
        return false;
    }
    if (ground) {
        const auto grounded = env->GetBooleanField(player, ground);
        if (!clear_jni_error(env)) {
            frame.grounded = grounded != JNI_FALSE;
        } else if (require_ground) {
            return false;
        }
    }
    if (!frame.grounded) {
        const auto mount = get_method(env, type, legacy ? "au" : "bZ", "()Z");
        const auto mounted = mount ? env->CallBooleanMethod(player, mount) : JNI_FALSE;
        const bool available = mount && !clear_jni_error(env);
        if (policy.wait_for_descent && !available) {
            return false;
        }
        frame.passenger = available && mounted != JNI_FALSE;
    }
    if (!policy.require_falling) {
        return true;
    }
    jobject motion = player;
    auto motion_type = type;
    if (!legacy) {
        const auto motion_field = get_field(env, type, "az", "Lfbb;");
        motion = motion_field ? checked_jni(env, env->GetObjectField(player, motion_field)) : nullptr;
        motion_type = motion ? checked_jni(env, env->GetObjectClass(motion)) : nullptr;
    }
    const auto y = motion_type ? get_field(env, motion_type, legacy ? "w" : "e", "D") : nullptr;
    if (!y) {
        return false;
    }
    frame.velocity_y = static_cast<float>(env->GetDoubleField(motion, y));
    return !clear_jni_error(env);
}

}

bool read_secondary_association_readiness(JNIEnv* env, GameVersion version, jclass client_type, jobject client,
                                          jobject player, const SecondaryAssociationPolicy& policy,
                                          SecondaryAssociationReadiness& frame) {
    const LocalFrame locals(env, 20);
    const auto type = locals ? checked_jni(env, env->GetObjectClass(player)) : nullptr;
    const bool legacy = version == GameVersion::legacy;
    const auto progress = type ? cooldown(env, type, player, legacy, policy.use_fixed_legacy_cooldown) : std::nullopt;
    if (!progress) {
        return false;
    }
    frame.cooldown = *progress;
    world_entities::Coordinates coordinates;
    TrajectoryPosition position;
    if (!coordinates.bind(env, JniClassLookup(env, client_type), type, world_entities::entity_profile(version)) ||
        !coordinates.current(env, player, position) || !read_motion(env, type, player, legacy, policy, frame)) {
        return false;
    }
    frame.y = position[1];
    if (policy.require_held_weapon) {
        const auto held = read_association_weapon(env, version, client_type, player, policy.allow_axe);
        if (!held) {
            return false;
        }
        frame.held_weapon = *held;
    }
    if (!legacy && policy.selection.range_extension == 0) {
        const auto hit = radar_crosshair_type(env, version, client_type, client);
        if (!hit) {
            return false;
        }
        frame.entity_crosshair = *hit == 2;
    }
    return std::isfinite(frame.y);
}

}
