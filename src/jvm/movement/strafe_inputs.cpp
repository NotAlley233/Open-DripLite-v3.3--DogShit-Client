#include "../minecraft.hpp"

#include "../visual/radar_colors.hpp"
#include "../utility/block_in_keys.hpp"
#include "../performance_counter.hpp"
#include "../scheduled_window_route.hpp"
#include "../combat/aim_assist_inputs.hpp"
#include "../world_entities.hpp"
#include "../../modules/movement/strafe.hpp"
#include "../../modules/movement/strafe_geometry.hpp"

#include <chrono>
#include <memory>

namespace opendrip {
namespace {

using namespace world_entities;

uint64_t unix_millis() noexcept {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}

struct ReleaseTarget {
    JNIEnv* env;

    void operator()(jobject target) const noexcept {
        env->DeleteGlobalRef(target);
    }
};

struct Module36Inputs {
    JNIEnv* env;
    GameVersion version;
    jclass client_type;
    jobject player, world, settings;
    WorldEntityFrame* entities;
    const Module36Options& options;
    Module36Geometry& geometry;
    const OpenDripJvmHudRadarPolicyV1& radar;
    const HudRadarRosterState& roster;
    const HudPlayerExclusions* exclusions;
    bool secondary_enabled;
    uint64_t secondary_attack_millis;
    uint64_t frame_millis;
    ScheduledWindowEvents& events;
    ScheduledWindowRoute& route;

    Module36Host host(bool interactable, bool live_frame) noexcept;
    void select_target(float bearing, float range);
    bool input_allowed(const Module36Options& config);
    std::optional<Module36Hit> hit();
    int movement_mask(float range);
    void set_binding(Module39Binding binding, bool pressed, bool suppress_repeat);
    void reconcile(Module39Binding binding);
    bool read_attack_ages();
    bool target_excluded() const;
    Module39Keys& keys();

    Module36Player local{};
    std::optional<Module36Target> target{};
    std::unique_ptr<_jobject, ReleaseTarget> target_ref{nullptr, ReleaseTarget{env}};
    jclass entity_type = nullptr, living_type = nullptr;
    jfieldID hurt_time = nullptr;
    bool target_sampled = false, attack_ages_sampled = false;
    Module39Keys bindings{};
    bool bindings_checked = false;
};

Module36Host Module36Inputs::host(bool interactable, bool live_frame) noexcept {
    return {
        this,
        interactable,
        live_frame,
        [](void*) { return performance_millis(); },
        [](void* context, float bearing, float range) {
            static_cast<Module36Inputs*>(context)->select_target(bearing, range);
        },
        [](void* context, const Module36Options& options) {
            return static_cast<Module36Inputs*>(context)->input_allowed(options);
        },
        [](void* context) { return static_cast<Module36Inputs*>(context)->hit(); },
        [](void* context, float range) { return static_cast<Module36Inputs*>(context)->movement_mask(range); },
        [](void* context, Module39Binding binding, bool pressed, bool suppress_repeat) {
            static_cast<Module36Inputs*>(context)->set_binding(binding, pressed, suppress_repeat);
        },
        [](void* context, Module39Binding binding) { static_cast<Module36Inputs*>(context)->reconcile(binding); },
    };
}

void Module36Inputs::select_target(float bearing, float range) {
    const bool modern = version == GameVersion::modern;
    const JniClassLookup lookup(env, client_type);
    const auto& profile = entity_profile(version);
    entity_type = lookup.find(profile.entity_type);
    living_type = lookup.find(modern ? "bvi" : "pr");
    const auto player_type = lookup.find(modern ? "coy" : "wn");
    if (!entity_type || !living_type || !player_type || !env->IsInstanceOf(player, living_type)) {
        return;
    }

    Coordinates coordinates;
    const auto yaw = get_field(env, entity_type, modern ? "aA" : "y", "F");
    const auto dead = bind_death_flag(env, version, entity_type, living_type);
    const auto health = get_method(env, living_type, modern ? "eD" : "bn", "()F");
    hurt_time = get_field(env, living_type, modern ? "aN" : "au", "I");
    if (!yaw || !health || !hurt_time || !dead ||
        !coordinates.bind_current(env, lookup, entity_type, profile) ||
        !coordinates.current(env, player, local.position)) {
        return;
    }

    local.yaw = env->GetFloatField(player, yaw);
    if (clear_jni_error(env)) {
        return;
    }
    int32_t highest_hurt_time = 0;
    const bool scanned = visit_world_entities(env, version, world, entities, [&](EntitySample& sample) {
        if (!env->IsInstanceOf(sample.entity, player_type) || env->IsSameObject(sample.entity, player)) {
            return true;
        }
        const bool unavailable = env->GetBooleanField(sample.entity, dead);
        if (clear_jni_error(env)) {
            return false;
        }
        if (unavailable) {
            return true;
        }
        const auto remaining_health = env->CallFloatMethod(sample.entity, health);
        if (clear_jni_error(env)) {
            return false;
        }
        if (remaining_health <= 0.0f) {
            return true;
        }

        Module36Target candidate;
        if (!sample.current(env, coordinates, candidate.position)) {
            return false;
        }
        if (!module36_candidate_in_range(local, candidate, bearing, range)) {
            return true;
        }
        candidate.hurt_time = env->GetIntField(sample.entity, hurt_time);
        if (clear_jni_error(env)) {
            return false;
        }
        if (candidate.hurt_time >= highest_hurt_time) {
            target_ref.reset(checked_jni(env, env->NewGlobalRef(sample.entity)));
            if (!target_ref) {
                return false;
            }
            highest_hurt_time = candidate.hurt_time;
            target = candidate;
        }
        return true;
    });
    if (!scanned) {
        return;
    }
    if (target) {
        const auto id = get_field(env, entity_type, modern ? "p" : "c", "I");
        if (!id) {
            return;
        }
        target->id = env->GetIntField(target_ref.get(), id);
        if (clear_jni_error(env)) {
            return;
        }
    }
    target_sampled = true;
}

bool Module36Inputs::input_allowed(const Module36Options& config) {
    if (config.activation_key != 0 && GetAsyncKeyState(config.activation_key) >= 0) {
        return false;
    }
    const int forward = keys().physical_virtual_key(Module39Binding::forward);
    if (forward == 0 || GetAsyncKeyState(forward) >= 0) {
        return false;
    }
    if (config.require_held_weapon &&
        !read_association_weapon(env, version, client_type, player, false).value_or(false)) {
        return false;
    }
    if (!config.require_attack) {
        return true;
    }
    return secondary_enabled ? frame_millis - secondary_attack_millis <= 200 : GetAsyncKeyState(VK_LBUTTON) < 0;
}

bool Module36Inputs::read_attack_ages() {
    if (attack_ages_sampled) {
        return true;
    }
    const bool modern = version == GameVersion::modern;
    const auto age = get_field(env, entity_type, modern ? "af" : "W", "I");
    const auto attack_age = get_field(env, living_type, modern ? "cc" : "bl", "I");
    if (!age || !attack_age) {
        return false;
    }
    local.age = env->GetIntField(player, age);
    if (clear_jni_error(env)) {
        return false;
    }
    local.last_attack_age = env->GetIntField(player, attack_age);
    attack_ages_sampled = !clear_jni_error(env);
    return attack_ages_sampled;
}

std::optional<Module36Hit> Module36Inputs::hit() {
    if (!target_sampled) {
        return std::nullopt;
    }
    const auto local_hurt = env->GetIntField(player, hurt_time);
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    Module36Hit sample{local_hurt, 0, 0, std::nullopt};
    if (local_hurt >= 9 || !target) {
        return sample;
    }
    if (!read_attack_ages()) {
        return std::nullopt;
    }
    sample.local_age = local.age;
    sample.last_attack_age = local.last_attack_age;
    sample.target = Module36TargetHit{target->id, target->hurt_time};
    return sample;
}

bool Module36Inputs::target_excluded() const {
    const bool team_identity = options.exclude_teammates && radar.match_team_object;
    const bool team_prefix = options.exclude_teammates && radar.match_team_prefix;
    const auto* classified = options.exclude_classified_players ? exclusions : nullptr;
    if (!options.exclude_listed && !classified && !team_identity && !team_prefix) {
        return false;
    }
    HudRadarColors colors;
    const JniClassLookup lookup(env, client_type);
    if (!colors.bind(env, lookup, version, entity_type, false, team_identity, team_prefix, false,
                     options.exclude_listed || classified)) {
        return true;
    }
    if (options.exclude_listed) {
        const auto membership = colors.memberships(env, target_ref.get(), &roster.members, nullptr);
        if (!membership || membership->listed) {
            return true;
        }
    }
    const auto team = colors.same_team(env, player, target_ref.get(), team_identity, team_prefix);
    if (!team || *team) {
        return true;
    }
    if (classified) {
        const auto membership = colors.memberships(env, target_ref.get(), nullptr, classified);
        return !membership || membership->excluded;
    }
    return false;
}

int Module36Inputs::movement_mask(float range) {
    if (!target_sampled) {
        return 1;
    }
    const bool excluded = target && target_excluded();
    if (!excluded && !read_attack_ages()) {
        return 1;
    }
    return geometry.movement_mask(local, target ? &*target : nullptr, range, excluded);
}

Module39Keys& Module36Inputs::keys() {
    if (!bindings_checked) {
        bindings_checked = true;
        bindings.bind(env, version, client_type, settings);
    }
    return bindings;
}

void Module36Inputs::set_binding(Module39Binding binding, bool pressed, bool suppress_repeat) {
    auto& current = keys();
    if (current.binding_down(binding) == pressed) {
        return;
    }
    const auto vk = current.physical_virtual_key(binding);
    if (vk != 0 && events.enqueue({unix_millis(), vk, pressed})) {
        route.queue_movement_filter(vk, suppress_repeat);
    }
}

void Module36Inputs::reconcile(Module39Binding binding) {
    const auto vk = keys().physical_virtual_key(binding);
    if (vk != 0) {
        set_binding(binding, GetAsyncKeyState(vk) < 0, false);
    }
}

}

void Minecraft::sample_module36(JNIEnv* env, GameVersion version, const Module36Options& options, Module36& state,
                                Module36Geometry& geometry, const OpenDripJvmHudRadarPolicyV1& radar,
                                const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions,
                                bool allowed, bool deactivating, bool secondary_enabled, uint64_t secondary_attack_millis,
                                ScheduledWindowEvents& events, ScheduledWindowRoute& route) {
    if (!client_class_ || !instance_ || !settings_ || (!deactivating && (!world_ || !player_))) {
        return;
    }
    const auto frame_millis = unix_millis();
    const LocalFrame refs(env, 48);
    const auto client = refs ? checked_jni(env, env->GetStaticObjectField(client_class_, instance_)) : nullptr;
    if (!client) {
        return;
    }
    const auto settings = checked_jni(env, env->GetObjectField(client, settings_));
    const auto world = deactivating ? nullptr : checked_jni(env, env->GetObjectField(client, world_));
    const auto player = deactivating ? nullptr : checked_jni(env, env->GetObjectField(client, player_));
    bool interactable = false;
    if (allowed && settings && current_screen_) {
        const auto screen = env->GetObjectField(client, current_screen_);
        interactable = !clear_jni_error(env) && !screen;
    }
    auto* entities = interactable && player && world ? &world_entities_ : nullptr;
    Module36Inputs inputs{env, version, client_class_, player, world, settings, entities, options, geometry, radar,
                          roster, exclusions, secondary_enabled, secondary_attack_millis, frame_millis, events, route};
    const auto host = inputs.host(interactable, player && world);
    if (deactivating) {
        state.deactivate(host);
    } else {
        state.phase_one(options, host);
    }
}

}
