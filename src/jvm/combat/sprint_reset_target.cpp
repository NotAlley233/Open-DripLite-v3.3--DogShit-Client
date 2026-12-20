#include "sprint_reset_target.hpp"

#include "../nearest_player.hpp"
#include "../world_entities.hpp"

namespace opendrip {

using namespace world_entities;

std::optional<Module1Hit> read_module1_hit(JNIEnv* env, GameVersion version, jclass client_type,
                                          jobject world, jobject player, WorldEntityFrame& entities,
                                          int32_t associated_id) {
    if (!env || !client_type || !world || !player || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame refs(env);
    if (!refs) {
        return std::nullopt;
    }
    const bool modern = version == GameVersion::modern;
    const JniClassLookup lookup(env, client_type);
    const auto& profile = entity_profile(version);
    const auto entity_type = lookup.find(profile.entity_type);
    const auto living_type = lookup.find(modern ? "bvi" : "pr");
    if (!entity_type || !living_type || !env->IsInstanceOf(player, living_type)) {
        return std::nullopt;
    }

    const auto age = get_field(env, entity_type, modern ? "af" : "W", "I");
    const auto last_attack = get_field(env, living_type, modern ? "cc" : "bl", "I");
    const auto hurt = get_field(env, living_type, modern ? "aN" : "au", "I");
    if (!age || !last_attack || !hurt) {
        return std::nullopt;
    }

    const auto read_hit = [&](jobject target) -> std::optional<Module1Hit> {
        Module1Hit hit{};
        hit.last_attack_age = env->GetIntField(player, last_attack);
        hit.age = env->GetIntField(player, age);
        hit.target_hurt_time = env->GetIntField(target, hurt);
        return clear_jni_error(env) ? std::nullopt : std::optional{hit};
    };

    if (associated_id != -1) {
        const auto id = get_field(env, entity_type, modern ? "p" : "c", "I");
        auto* target = id ? entities.find_by_id(env, id, associated_id, EntityGroup::players) : nullptr;
        return target ? read_hit(target->entity) : std::nullopt;
    }

    const auto nearest = read_nearest_player(env, version, client_type, world, player, &entities);
    return nearest ? read_hit(nearest) : std::nullopt;
}

}
