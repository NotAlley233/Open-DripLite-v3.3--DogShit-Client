#include "fireballs_entities.hpp"

#include "../world_entities.hpp"

#include <algorithm>

namespace opendrip {

namespace {

using namespace world_entities;

class FireballBounds {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup, jclass entity_type, const EntityProfile& profile) {
        const bool modern = profile.position_type != nullptr;
        const auto bounds_type = lookup.find(modern ? "faw" : "aug");
        bounds_ = get_field(env, entity_type, modern ? "aC" : "f", modern ? "Lfaw;" : "Laug;");
        return bounds_type && bounds_ &&
               bind_axes(env, bounds_type, {"a", "b", "c"}, bounds_min_) &&
               bind_axes(env, bounds_type, {"d", "e", "f"}, bounds_max_);
    }

    bool read(JNIEnv* env, EntitySample& entity, FireballWarningPosition& minimum,
              FireballWarningPosition& maximum) const {
        const auto bounds = entity.bounding_box(env, bounds_).value_or(nullptr);
        return bounds && read_axes(env, bounds, bounds_min_, minimum) && read_axes(env, bounds, bounds_max_, maximum);
    }

private:
    jfieldID bounds_ = nullptr;
    CoordinateFields bounds_min_{}, bounds_max_{};
};

}

bool read_fireball_warning_entities(JNIEnv* env, GameVersion version, jclass client_type,
                                    world_entities::WorldEntityFrame& frame,
                                    const FireballWarningCamera& camera, bool arrows,
                                    std::vector<FireballWarningEntity>& entities) {
    using namespace world_entities;

    entities.clear();
    if (!env || !client_type || env->ExceptionCheck()) {
        return false;
    }
    if (frame.empty()) {
        return true;
    }
    const LocalFrame locals(env, 20);
    if (!locals) {
        return false;
    }
    const JniClassLookup lookup(env, client_type);
    const auto& profile = entity_profile(version);
    const auto entity_type = lookup.find(profile.entity_type);
    const auto fireball_type = lookup.find(profile.fireball_type);
    Coordinates coordinates;
    Velocities velocities;
    FireballBounds bounds;
    if (!entity_type || !fireball_type || !velocities.bind(env, lookup, entity_type, profile) ||
        !(arrows ? coordinates.bind(env, lookup, entity_type, profile)
                 : coordinates.bind_current(env, lookup, entity_type, profile)) ||
        (arrows && !bounds.bind(env, lookup, entity_type, profile))) {
        return false;
    }
    const bool sampled = frame.visit(env, [&](EntitySample& sample) {
        if (!sample.is_fireball(env, fireball_type)) {
            return true;
        }
        FireballWarningEntity fireball{};
        if (!sample.velocity(env, velocities, fireball.velocity)) {
            return false;
        }
        if (std::all_of(fireball.velocity.begin(), fireball.velocity.end(),
                        [](double axis) { return static_cast<float>(axis) == 0.0f; })) {
            return true;
        }
        if (!sample.current(env, coordinates, fireball.position)) {
            return false;
        }
        if (!fireball_approaching(fireball, camera)) {
            return true;
        }
        if (arrows && (!bounds.read(env, sample, fireball.bounds_min, fireball.bounds_max) ||
                       !sample.previous(env, coordinates, fireball.previous))) {
            return false;
        }
        entities.push_back(fireball);
        return true;
    }, EntityGroup::other);
    if (!sampled) {
        entities.clear();
    }
    return sampled;
}

}
