#include "sprint_inputs.hpp"

#include "../utility/block_in_keys.hpp"
#include "../world_entities.hpp"

namespace opendrip {

Module35Inputs::Module35Inputs(JNIEnv* env, GameVersion version, jclass client_type, jobject player, jobject settings,
                               std::optional<bool>* frame_sprinting)
    : env_(env), version_(version), client_type_(client_type), player_(player), settings_(settings),
      frame_sprinting_(frame_sprinting) {}

Module35Host Module35Inputs::host() noexcept {
    return {
        this,
        [](void* context, bool pressed) { static_cast<Module35Inputs*>(context)->set_binding(pressed); },
        [](void* context) { return static_cast<Module35Inputs*>(context)->sprinting(); },
        [](void* context, bool enabled) { static_cast<Module35Inputs*>(context)->set_sprinting(enabled); },
    };
}

void Module35Inputs::set_binding(bool pressed) const {
    if (!env_ || !client_type_ || !settings_ || env_->ExceptionCheck()) {
        return;
    }
    const LocalFrame refs(env_, 8);
    Module39Keys keys;
    if (refs && keys.bind(env_, version_, client_type_, settings_, false)) {
        keys.set_binding(Module39Binding::sprint, pressed);
    }
}

void Module35Inputs::bind_entity() {
    if (entity_checked_ || !env_ || !client_type_ || !player_ || env_->ExceptionCheck()) {
        return;
    }
    const LocalFrame refs(env_, 4);
    if (!refs) {
        return;
    }
    entity_checked_ = true;
    const auto& profile = world_entities::entity_profile(version_);
    const auto entity = JniClassLookup(env_, client_type_).find(profile.entity_type);
    if (!entity || !env_->IsInstanceOf(player_, entity)) {
        return;
    }
    const bool modern = version_ == GameVersion::modern;
    sprinting_ = world_entities::get_method(env_, entity, modern ? "cj" : "aw", "()Z");
    set_sprinting_ = world_entities::get_method(env_, entity, modern ? "h" : "d", "(Z)V");
}

bool Module35Inputs::sprinting() {
    if (frame_sprinting_ && frame_sprinting_->has_value()) {
        return **frame_sprinting_;
    }
    bind_entity();
    if (!sprinting_ || env_->ExceptionCheck()) {
        return false;
    }
    const auto enabled = env_->CallBooleanMethod(player_, sprinting_);
    const bool sprint = !clear_jni_error(env_) && enabled != JNI_FALSE;
    if (frame_sprinting_) {
        *frame_sprinting_ = sprint;
    }
    return sprint;
}

void Module35Inputs::set_sprinting(bool enabled) {
    bind_entity();
    if (set_sprinting_ && !env_->ExceptionCheck()) {
        env_->CallVoidMethod(player_, set_sprinting_, enabled ? JNI_TRUE : JNI_FALSE);
        clear_jni_error(env_);
        if (frame_sprinting_) {
            *frame_sprinting_ = enabled;
        }
    }
}

}
