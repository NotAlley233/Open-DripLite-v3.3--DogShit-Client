#include "../minecraft.hpp"

#include "../../modules/combat/hit_select.hpp"
#include "../settings/friends_target.hpp"
#include "../nearest_player.hpp"
#include "../world_entities.hpp"

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;

int32_t read_int_field(JNIEnv* env, jobject owner, jfieldID field) {
    if (!field) {
        return 0;
    }
    const auto value = env->GetIntField(owner, field);
    return clear_jni_error(env) ? 0 : value;
}

struct Module44Inputs {
    JNIEnv* env;
    GameVersion version;
    jclass client_type;
    jobject client;
    jobject player;
    jobject nearest;
    jclass living_type;
    jfieldID hurt_time;

    Module44Crosshair crosshair() const {
        const auto hit = read_crosshair_entity(env, version, client_type, client);
        if (!hit) {
            return {};
        }
        if (env->IsSameObject(hit, nearest)) {
            return {true, std::nullopt};
        }
        const auto hurt = env->IsInstanceOf(hit, living_type) ? read_int_field(env, hit, hurt_time) : 0;
        return {false, hurt};
    }

    void swing() const {
        const bool modern = version == GameVersion::modern;
        const auto swinging_field = get_field(env, living_type, modern ? "aI" : "ar", "Z");
        const auto progress_field = get_field(env, living_type, modern ? "aK" : "as", "I");
        if (!swinging_field || !progress_field) {
            return;
        }
        const auto swinging = env->GetBooleanField(player, swinging_field);
        if (clear_jni_error(env)) {
            return;
        }
        const auto progress = env->GetIntField(player, progress_field);
        if (clear_jni_error(env)) {
            return;
        }
        const auto duration_method = get_method(env, living_type, modern ? "F" : "n", "()I");
        const auto duration = duration_method
            ? env->CallNonvirtualIntMethod(player, living_type, duration_method) : 0;
        if (clear_jni_error(env) || (swinging && progress >= 0 && progress < duration / 2)) {
            return;
        }
        env->SetIntField(player, progress_field, -1);
        if (!clear_jni_error(env)) {
            env->SetBooleanField(player, swinging_field, JNI_TRUE);
            clear_jni_error(env);
        }
    }
};

}

void Minecraft::sample_module44(JNIEnv* env, GameVersion version, const Module44Options& options, Module44& module,
                                bool input_allowed) {
    if (!input_allowed || !env || !current_screen_ || env->ExceptionCheck()) {
        module.phase_one(options, {}, {});
        return;
    }
    const LocalFrame refs(env, 24);
    const auto host = refs ? hud_sample_host(env) : std::nullopt;
    const auto settings = host ? hud_sample_settings(env, *host) : nullptr;
    const auto screen = settings ? env->GetObjectField(host->client, current_screen_) : nullptr;
    if (!settings || clear_jni_error(env) || screen) {
        module.phase_one(options, {}, {});
        return;
    }

    const bool modern = version == GameVersion::modern;
    const JniClassLookup lookup(env, client_class_);
    const auto living = lookup.find(modern ? "bvi" : "pr");
    const auto entity = lookup.find(world_entities::entity_profile(version).entity_type);
    if (!living || !entity || !env->IsInstanceOf(host->player, living)) {
        module.phase_one(options, {}, {});
        return;
    }

    const auto nearest = read_nearest_player(env, version, client_class_, host->world, host->player,
                                             &world_entities_);
    const auto hurt_time = get_field(env, living, modern ? "aN" : "au", "I");
    const auto age = get_field(env, entity, modern ? "af" : "W", "I");
    const auto last_attack = get_field(env, living, modern ? "cc" : "bl", "I");
    Module44Frame frame{};
    frame.interactable = true;
    frame.local_hurt_time = read_int_field(env, host->player, hurt_time);
    frame.local_age = read_int_field(env, host->player, age);
    frame.last_attack_age = read_int_field(env, host->player, last_attack);
    if (nearest) {
        const auto id = get_field(env, entity, modern ? "p" : "c", "I");
        frame.nearest = Module44Target{read_int_field(env, nearest, id), read_int_field(env, nearest, hurt_time)};
    }

    Module44Inputs inputs{env, version, client_class_, host->client, host->player, nearest, living, hurt_time};
    const Module44Host callbacks{
        &inputs,
        [](void* context) { return static_cast<Module44Inputs*>(context)->crosshair(); },
        [](void* context) { static_cast<Module44Inputs*>(context)->swing(); },
    };
    module.phase_one(options, frame, callbacks);
}

}
