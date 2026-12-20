#include "velocity_inputs.hpp"

#include "../utility/block_in_keys.hpp"
#include "../world_entities.hpp"

namespace opendrip {
namespace {

using namespace world_entities;

bool read_players(JNIEnv* env, GameVersion version, const JniClassLookup& lookup, jobject world,
                  jobject player, jclass entity, jclass living, jfieldID hurt,
                  const Coordinates& coordinates, bool read_target, WorldEntityFrame* entities,
                  std::vector<Module38Candidate>& players) {
    const bool modern = version == GameVersion::modern;
    const auto player_type = lookup.find(modern ? "coy" : "wn");
    if (!player_type) {
        return false;
    }
    jfieldID id = nullptr, dead = nullptr;
    jmethodID health = nullptr;
    if (read_target) {
        id = get_field(env, entity, modern ? "p" : "c", "I");
        health = get_method(env, living, modern ? "eD" : "bn", "()F");
        dead = bind_death_flag(env, version, entity, living);
        if (!id || !hurt || !health || !dead) {
            return false;
        }
    }

    return visit_world_entities(env, version, world, entities, [&](EntitySample& sample) {
        if (!env->IsInstanceOf(sample.entity, player_type)) {
            return true;
        }
        Module38Candidate candidate;
        candidate.local_player = env->IsSameObject(sample.entity, player) == JNI_TRUE;
        if (!candidate.local_player && !sample.current(env, coordinates, candidate.position)) {
            return false;
        }
        if (read_target && !candidate.local_player) {
            candidate.dead = env->GetBooleanField(sample.entity, dead) != JNI_FALSE;
            if (clear_jni_error(env)) {
                return false;
            }
            if (!candidate.dead) {
                candidate.health = env->CallFloatMethod(sample.entity, health);
                if (clear_jni_error(env)) {
                    return false;
                }
                if (!(candidate.health <= 0.0f)) {
                    candidate.id = env->GetIntField(sample.entity, id);
                    if (clear_jni_error(env)) {
                        return false;
                    }
                    candidate.hurt_time = env->GetIntField(sample.entity, hurt);
                    if (clear_jni_error(env)) {
                        return false;
                    }
                }
            }
        }
        players.push_back(candidate);
        return true;
    });
}

}

Module38Inputs::Module38Inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject world,
                               jobject player, jobject settings)
    : env_(env), version_(version), client_type_(client_type), world_(world), player_(player), settings_(settings) {}

bool Module38Inputs::read_frame(const Module38Options& options, Module38Frame& frame, WorldEntityFrame* entities) {
    const bool modern = version_ == GameVersion::modern;
    frame.version = host_selection();
    frame.world_available = world_ != nullptr;
    frame.settings_available = settings_ != nullptr;
    frame.player_available = player_ != nullptr;
    frame.players.clear();
    if (!frame.world_available || !frame.settings_available || !frame.player_available) {
        return true;
    }
    if (!env_ || !client_type_ || env_->ExceptionCheck()) {
        return false;
    }
    const LocalFrame refs(env_, 12);
    if (!refs) {
        return false;
    }
    const JniClassLookup lookup(env_, client_type_);
    const auto& profile = entity_profile(version_);
    const auto entity = lookup.find(profile.entity_type);
    const auto living = lookup.find(modern ? "bvi" : "pr");
    if (!entity || !living || !env_->IsInstanceOf(player_, living)) {
        return false;
    }

    const auto hurt = get_field(env_, living, modern ? "aN" : "au", "I");
    if (!hurt) {
        return false;
    }
    frame.hurt_time = env_->GetIntField(player_, hurt);
    if (clear_jni_error(env_)) {
        return false;
    }
    if (options.check_target_hurt) {
        const auto age = get_field(env_, entity, modern ? "af" : "W", "I");
        const auto last_attack = get_field(env_, living, modern ? "cc" : "bl", "I");
        if (!age || !last_attack) {
            return false;
        }
        frame.age = env_->GetIntField(player_, age);
        if (clear_jni_error(env_)) {
            return false;
        }
        frame.last_attack_age = env_->GetIntField(player_, last_attack);
        if (clear_jni_error(env_)) {
            return false;
        }
    }
    if (options.require_sprinting || options.mode == 1) {
        const auto sprinting = get_method(env_, entity, modern ? "cj" : "aw", "()Z");
        if (!sprinting) {
            return false;
        }
        frame.sprinting = env_->CallBooleanMethod(player_, sprinting) != JNI_FALSE;
        if (clear_jni_error(env_)) {
            return false;
        }
    }
    if (options.mode == 1) {
        const auto ground = get_field(env_, entity, modern ? "aD" : "C", "Z");
        if (!ground) {
            return false;
        }
        frame.on_ground = env_->GetBooleanField(player_, ground) != JNI_FALSE;
        if (clear_jni_error(env_)) {
            return false;
        }
    }
    if (options.mode == 0 || options.mode == 1) {
        const auto motion_type = modern ? lookup.find(profile.position_type) : entity;
        motion_ = modern ? get_field(env_, entity, "az", profile.position_descriptor) : nullptr;
        if (!motion_type || (modern && !motion_)) {
            return false;
        }
        const auto motion_axes = modern ? profile.current : Axes{"v", "w", "x"};
        const auto owner = motion_owner();
        if (!owner || !bind_axes(env_, motion_type, motion_axes, motion_fields_) ||
            !read_axes(env_, owner, motion_fields_, frame.velocity)) {
            return false;
        }
    }

    const bool alternate_range = options.mode == 0 && !(options.away_min <= 100.0f && options.away_max <= 100.0f);
    if (!options.require_nearby && !options.check_target_hurt && !alternate_range) {
        return true;
    }
    const auto yaw = get_field(env_, entity, modern ? "aA" : "y", "F");
    Coordinates coordinates;
    if (!yaw || !coordinates.bind_current(env_, lookup, entity, profile) ||
        !coordinates.current(env_, player_, frame.position)) {
        return false;
    }
    frame.yaw = env_->GetFloatField(player_, yaw);
    return !clear_jni_error(env_) && read_players(env_, version_, lookup, world_, player_, entity, living, hurt,
                                                  coordinates, options.check_target_hurt, entities, frame.players);
}

jobject Module38Inputs::motion_owner() const {
    return motion_ ? checked_jni(env_, env_->GetObjectField(player_, motion_)) : player_;
}

bool Module38Inputs::write_horizontal_velocity(double x, double z) const {
    if (!motion_fields_[0] || !motion_fields_[2]) {
        return false;
    }
    const LocalFrame refs(env_, 1);
    const auto owner = refs ? motion_owner() : nullptr;
    if (!owner) {
        return false;
    }
    env_->SetDoubleField(owner, motion_fields_[0], x);
    if (clear_jni_error(env_)) {
        return false;
    }
    env_->SetDoubleField(owner, motion_fields_[2], z);
    return !clear_jni_error(env_);
}

std::optional<WindowBindingMessages> Module38Inputs::jump_key() {
    Module39Keys keys;
    if (!keys.bind(env_, version_, client_type_, settings_)) {
        return std::nullopt;
    }
    return Module39Keys::window_messages(version_, keys.physical_virtual_key(Module39Binding::jump));
}

}
