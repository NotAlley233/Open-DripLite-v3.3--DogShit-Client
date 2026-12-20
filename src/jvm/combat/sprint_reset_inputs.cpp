#include "../minecraft.hpp"

#include "sprint_reset_target.hpp"
#include "../movement/sprint_inputs.hpp"
#include "../utility/block_in_keys.hpp"
#include "../performance_counter.hpp"
#include "../scheduled_window_route.hpp"
#include "aim_assist_inputs.hpp"
#include "../world_entities.hpp"
#include "../../modules/combat/sprint_reset.hpp"

namespace opendrip {
namespace {

class Module1Inputs {
public:
    Module1Inputs(JNIEnv* env, GameVersion version, jclass client, jobject player, jobject world, jobject settings,
                  world_entities::WorldEntityFrame& entities, int32_t associated_id, ScheduledWindowRoute& route,
                  std::optional<bool>& frame_sprinting)
        : env_(env), version_(version), client_(client), player_(player), world_(world), settings_(settings),
          entities_(entities), associated_id_(associated_id), route_(route),
          sprint_(env, version, client, player, settings, &frame_sprinting) {}

    Module1Host host(bool interactable) noexcept;

private:
    bool sprinting();
    int16_t forward_key_state();
    bool restore_forward();
    void set_binding(Module39Binding binding, bool pressed);
    void set_horizontal_collision();
    Module39Keys& physical_keys();
    Module39Keys& logical_keys();

    JNIEnv* env_;
    GameVersion version_;
    jclass client_;
    jobject player_, world_, settings_;
    world_entities::WorldEntityFrame& entities_;
    int32_t associated_id_;
    ScheduledWindowRoute& route_;
    Module35Inputs sprint_;
    bool checked_physical_keys_ = false, checked_logical_keys_ = false;
    Module39Keys physical_keys_, logical_keys_;
};

Module1Host Module1Inputs::host(bool interactable) noexcept {
    return {
        this,
        interactable,
        [](void* user) { return static_cast<Module1Inputs*>(user)->sprinting(); },
        [](void* user) { return static_cast<Module1Inputs*>(user)->forward_key_state(); },
        [](void* user) {
            const auto& self = *static_cast<Module1Inputs*>(user);
            return read_association_weapon(self.env_, self.version_, self.client_, self.player_, false).value_or(false);
        },
        [](void* user) {
            const auto& self = *static_cast<Module1Inputs*>(user);
            return read_module1_hit(self.env_, self.version_, self.client_, self.world_, self.player_,
                                    self.entities_, self.associated_id_);
        },
        [](void*) { return performance_millis(); },
        [](void* user, Module39Binding binding, bool pressed) {
            static_cast<Module1Inputs*>(user)->set_binding(binding, pressed);
        },
        [](void* user) { return static_cast<Module1Inputs*>(user)->restore_forward(); },
        [](void* user) {
            return static_cast<Module1Inputs*>(user)->logical_keys().binding_down(Module39Binding::sprint);
        },
        [](void* user) { static_cast<Module1Inputs*>(user)->set_horizontal_collision(); },
    };
}

Module39Keys& Module1Inputs::physical_keys() {
    if (!checked_physical_keys_) {
        checked_physical_keys_ = true;
        physical_keys_.bind(env_, version_, client_, settings_);
    }
    return physical_keys_;
}

Module39Keys& Module1Inputs::logical_keys() {
    if (!checked_logical_keys_) {
        checked_logical_keys_ = true;
        logical_keys_.bind(env_, version_, client_, settings_, false);
    }
    return logical_keys_;
}

bool Module1Inputs::sprinting() {
    const auto host = sprint_.host();
    return host.sprinting(host.context);
}

int16_t Module1Inputs::forward_key_state() {
    const int key = physical_keys().physical_virtual_key(Module39Binding::forward);
    return key ? GetAsyncKeyState(key) : 0;
}

bool Module1Inputs::restore_forward() {
    return physical_keys().scan_code(Module39Binding::forward) <= 0 || forward_key_state() < 0;
}

void Module1Inputs::set_binding(Module39Binding binding, bool pressed) {
    if (binding == Module39Binding::sprint || (binding == Module39Binding::sneak && version_ == GameVersion::legacy)) {
        logical_keys().set_binding(binding, pressed);
        return;
    }
    auto message = Module39Keys::window_messages(version_, physical_keys().physical_virtual_key(binding));
    if (message) {
        if (version_ == GameVersion::legacy) {
            message->down.lparam = 1;
            message->up.lparam = 0xc0000001;
        }
        route_.send_binding(*message, pressed);
    }
}

void Module1Inputs::set_horizontal_collision() {
    const bool modern = version_ == GameVersion::modern;
    const auto entity = JniClassLookup(env_, client_).find(world_entities::entity_profile(version_).entity_type);
    const auto field = entity ? world_entities::get_field(env_, entity, modern ? "P" : "D", "Z") : nullptr;
    if (field && player_ && env_->IsInstanceOf(player_, entity)) {
        env_->SetBooleanField(player_, field, JNI_TRUE);
        clear_jni_error(env_);
    }
}

}

void Minecraft::sample_module1(JNIEnv* env, GameVersion version, const Module1Options& options, Module1& module,
                               Module35& sprint, int32_t associated_id, bool allowed,
                               ScheduledWindowRoute& route, std::optional<bool>& frame_sprinting) {
    const LocalFrame refs(env, 32);
    const auto client = refs ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr;
    if (!client) {
        return;
    }
    const auto player = world_view_player_;
    const auto world = world_view_world_;
    const auto settings = world_view_settings_;
    bool interactable = false;
    if (allowed && player && world && settings && current_screen_) {
        const auto screen = env->GetObjectField(client, current_screen_);
        interactable = !clear_jni_error(env) && !screen;
    }
    Module1Inputs inputs(env, version, client_class_, player, world, settings, world_entities_,
                         associated_id, route, frame_sprinting);
    module.phase_one(options, inputs.host(interactable), sprint);
}

}
