#include "../minecraft.hpp"
#include "../world_entities.hpp"
#include "../../modules/movement/timer.hpp"

namespace opendrip {
namespace {

using world_entities::get_field;
using world_entities::get_method;

void write_module37_timer(JNIEnv* env, GameVersion version, jclass client_type, jobject client,
                          float factor, float& cached_factor) {
    if (factor == cached_factor) {
        return;
    }
    cached_factor = factor;
    if (!env || !client_type || !client || env->ExceptionCheck()) {
        return;
    }
    const LocalFrame refs(env, 12);
    if (!refs) {
        return;
    }
    const bool modern = version == GameVersion::modern;
    const auto timer_field = get_field(env, client_type, modern ? "T" : "Y", modern ? "Lfla$b;" : "Lavl;");
    const auto timer = timer_field ? checked_jni(env, env->GetObjectField(client, timer_field)) : nullptr;
    if (!timer) {
        return;
    }
    const JniClassLookup lookup(env, client_type);
    const auto timer_type = lookup.find(modern ? "fla$b" : "avl");
    const auto speed = timer_type ? get_field(env, timer_type, modern ? "i" : "d", "F") : nullptr;
    const float tick_rate = 20.0f * factor;
    if (speed) {
        env->SetFloatField(timer, speed, modern ? 1000.0f / tick_rate : factor);
        clear_jni_error(env);
    }
    env->DeleteLocalRef(timer);
    if (modern) {
        const auto world_type = lookup.find("gga");
        const auto world_field = get_field(env, client_type, "s", "Lgga;");
        const auto world = world_field ? checked_jni(env, env->GetObjectField(client, world_field)) : nullptr;
        const auto field = world && world_type ? get_field(env, world_type, "J", "Lbsu;") : nullptr;
        const auto rates = field ? checked_jni(env, env->GetObjectField(world, field)) : nullptr;
        const auto rates_type = rates ? lookup.find("bsu") : nullptr;
        const auto set_rate = rates_type ? get_method(env, rates_type, "a", "(F)V") : nullptr;
        if (set_rate) {
            env->CallVoidMethod(rates, set_rate, tick_rate);
            clear_jni_error(env);
        }
    }
}

}

void Minecraft::sample_module37(JNIEnv* env, GameVersion version, const Module37Options* options, Module37& state,
                                bool phase_six, bool trail_active, uint64_t now, bool (*key_down)(int32_t)) {
    const LocalFrame refs(env, 22);
    const auto client = refs && client_class_ && instance_
        ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr;
    const auto player = client && player_ ? checked_jni(env, env->GetObjectField(client, player_)) : nullptr;
    const auto world = client && world_ ? checked_jni(env, env->GetObjectField(client, world_)) : nullptr;
    const auto settings = client && settings_ ? checked_jni(env, env->GetObjectField(client, settings_)) : nullptr;

    struct Inputs {
        JNIEnv* env;
        GameVersion version;
        jclass client_type;
        jobject client, player;
        bool trail_active;
        bool (*key_down)(int32_t);
        float& factor;
        std::optional<std::array<double, 3>> velocity;

        double read_velocity(Module37Axis axis) {
            if (!velocity) {
                struct Vector { double x = 0, y = 0, z = 0; } vector;
                const LocalFrame refs(env, 12);
                if (refs) {
                    const JniClassLookup lookup(env, client_type);
                    const auto& profile = world_entities::entity_profile(version);
                    const auto entity = lookup.find(profile.entity_type);
                    world_entities::Velocities reader;
                    if (entity && reader.bind(env, lookup, entity, profile)) {
                        reader.read(env, player, vector);
                    }
                }
                velocity = std::array{vector.x, vector.y, vector.z};
            }
            return (*velocity)[static_cast<std::size_t>(axis)];
        }

        bool on_ground() const {
            const LocalFrame refs(env);
            const bool modern = version == GameVersion::modern;
            const auto entity = refs ? JniClassLookup(env, client_type).find(modern ? "bum" : "pk") : nullptr;
            const auto field = entity ? get_field(env, entity, modern ? "aD" : "C", "Z") : nullptr;
            const bool value = field && env->GetBooleanField(player, field);
            return !clear_jni_error(env) && value;
        }

        int32_t hurt_time() const {
            const LocalFrame refs(env);
            const bool modern = version == GameVersion::modern;
            const auto living = refs ? JniClassLookup(env, client_type).find(modern ? "bvi" : "pr") : nullptr;
            const auto field = living ? get_field(env, living, modern ? "aN" : "au", "I") : nullptr;
            const auto value = field ? env->GetIntField(player, field) : 0;
            return clear_jni_error(env) ? 0 : value;
        }
    } inputs{env, version, client_class_, client, player, trail_active, key_down, module37_timer_factor_, {}};

    const Module37Host host{
        &inputs,
        [](void* context, int32_t key) { return static_cast<Inputs*>(context)->key_down(key); },
        [](void* context, Module37Axis axis) { return static_cast<Inputs*>(context)->read_velocity(axis); },
        [](void* context) { return static_cast<Inputs*>(context)->on_ground(); },
        [](void* context) { return static_cast<Inputs*>(context)->hurt_time(); },
        [](void* context) { return static_cast<Inputs*>(context)->trail_active; },
        [](void* context) { return static_cast<Inputs*>(context)->factor; },
        [](void* context, float factor) {
            auto& in = *static_cast<Inputs*>(context);
            write_module37_timer(in.env, in.version, in.client_type, in.client, factor, in.factor);
        },
    };
    const Module37Frame frame{player != nullptr, world != nullptr, settings != nullptr, now};
    if (!options) {
        state.disable(host);
    } else if (phase_six) {
        state.phase_six(*options, frame, host);
    } else {
        state.phase_three(*options, frame, host);
    }
}

}
