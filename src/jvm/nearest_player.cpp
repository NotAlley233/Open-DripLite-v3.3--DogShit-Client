#include "nearest_player.hpp"

#include "world_entities.hpp"

#include <array>
#include <cmath>
#include <limits>
#include <memory>

namespace opendrip {
namespace {

using namespace world_entities;

float target_yaw_difference(float yaw, double dx, double dz) {
    constexpr double pi = 3.141592653589793;
    const float target_yaw = static_cast<float>(std::atan2(dz, dx) * 180.0 / pi - 90.0);
    float difference = std::fmod(yaw - target_yaw, 360.0f);
    if (difference >= 180.0f) {
        difference -= 360.0f;
    } else if (difference < -180.0f) {
        difference += 360.0f;
    }
    return difference;
}

}

jobject read_nearest_player(JNIEnv* env, GameVersion version, jclass client_type, jobject world, jobject player,
                            WorldEntityFrame* entities, float bearing, float range) {
    if (!env || !client_type || !world || !player || env->ExceptionCheck()) {
        return nullptr;
    }
    LocalFrame refs(env);
    if (!refs) {
        return nullptr;
    }

    const bool modern = version == GameVersion::modern;
    const JniClassLookup lookup(env, client_type);
    const auto& profile = entity_profile(version);
    const auto entity_type = lookup.find(profile.entity_type);
    const auto living_type = lookup.find(modern ? "bvi" : "pr");
    const auto player_type = entities ? nullptr : lookup.find(modern ? "coy" : "wn");
    if (!entity_type || !living_type || (!entities && !player_type) || !env->IsInstanceOf(player, living_type)) {
        return nullptr;
    }

    Coordinates coordinates;
    EntityVitality vitality;
    std::array<double, 3> position;
    const auto yaw_field = get_field(env, entity_type, modern ? "aA" : "y", "F");
    if (!yaw_field || !vitality.bind(env, version, entity_type, living_type) ||
        !coordinates.bind_current(env, lookup, entity_type, profile) ||
        !coordinates.current(env, player, position)) {
        return nullptr;
    }
    const float yaw = env->GetFloatField(player, yaw_field);
    if (clear_jni_error(env)) {
        return nullptr;
    }

    // The traversal releases each candidate's local references before visiting the next player.
    const auto release_target = [env](jobject target) { env->DeleteGlobalRef(target); };
    std::unique_ptr<_jobject, decltype(release_target)> nearest(nullptr, release_target);
    double nearest_distance = (std::numeric_limits<float>::max)();
    const float range_squared = range * range;
    const auto visit = [&](EntitySample& sample) {
        const auto candidate = sample.entity;
        if (player_type && !env->IsInstanceOf(candidate, player_type)) {
            return true;
        }
        const auto unavailable = sample.unavailable(env, vitality);
        if (!unavailable) {
            return false;
        }
        if (*unavailable || env->IsSameObject(candidate, player)) {
            return true;
        }
        std::array<double, 3> target_position;
        if (!sample.current(env, coordinates, target_position)) {
            return false;
        }
        const double dx = target_position[0] - position[0];
        const double dy = position[1] - target_position[1];
        const double dz = target_position[2] - position[2];
        const double distance = (dy * dy + dx * dx) + dz * dz;
        if ((bearing > 0.0f && target_yaw_difference(yaw, dx, dz) > bearing) || distance > range_squared ||
            !(distance < nearest_distance)) {
            return true;
        }
        nearest.reset(checked_jni(env, env->NewGlobalRef(candidate)));
        nearest_distance = distance;
        return nearest != nullptr;
    };
    const bool scanned = entities ? entities->visit(env, visit, EntityGroup::players)
                                  : visit_world_entities(env, version, world, nullptr, visit);
    return scanned && nearest ? refs.keep(checked_jni(env, env->NewLocalRef(nearest.get()))) : nullptr;
}

}
