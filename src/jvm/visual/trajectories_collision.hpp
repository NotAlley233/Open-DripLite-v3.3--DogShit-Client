#pragma once

#include <jni.h>

#include "../../modules/visual/trajectories.hpp"
#include "../world_entities.hpp"

namespace opendrip {

enum class GameVersion;
class JniClassLookup;

class TrajectoryBoundingBoxes {
public:
    bool bind(JNIEnv* env, const JniClassLookup& lookup, GameVersion version, jfieldID legacy_hit_point);
    std::optional<jobject> expand(jobject bounds, double margin) const;
    std::optional<jobject> intersection(jobject box, jobject start, jobject end) const;
    std::optional<bool> contains(jobject box, jobject point) const;
    bool read(jobject box, TrajectoryBounds& bounds) const;

private:
    JNIEnv* env_ = nullptr;
    jmethodID expand_ = nullptr;
    jmethodID clip_ = nullptr;
    jmethodID contains_ = nullptr;
    jfieldID legacy_hit_point_ = nullptr;
    jmethodID optional_present_ = nullptr;
    jmethodID optional_value_ = nullptr;
    std::array<jfieldID, 3> minimum_{}, maximum_{};
};

struct TrajectoryCollision {
    // Keep the caller's JNI local frame alive through every query in this batch.
    bool bind(JNIEnv* env, GameVersion version, jclass client_type, jobject world, jobject player,
              world_entities::WorldEntityFrame& entities);
    bool bind_block_ray(JNIEnv* env, GameVersion version, jclass client_type, jobject world, jobject player);
    TrajectoryQueries queries();
    std::optional<TrajectoryPosition> reclip_block(const TrajectoryPosition& from, const TrajectoryPosition& to);
    bool failed() const { return failed_; }

private:
    bool bind_world(jclass client_type, jclass world_type);
    bool bind_entities(GameVersion version, jclass client_type);
    std::optional<TrajectoryHit> hit(const TrajectoryPosition& from, const TrajectoryPosition& to, double diameter);
    jobject clip_block(jobject start, jobject end);
    jobject block_point(jobject result);
    std::optional<TrajectoryHit> block_hit(jobject start, jobject end);
    std::optional<TrajectoryHit> entity_hit(jobject start, jobject end, const TrajectoryPosition& to, double radius);
    std::optional<TrajectoryHit> read_entity_hit(world_entities::EntitySample& entity, jobject bounds, jobject point,
                                                 const TrajectoryPosition& to);
    bool water(const TrajectoryPosition& position);
    bool check();

    template <typename Reference>
    Reference checked(Reference reference) { return check() ? reference : nullptr; }

    JNIEnv* env_ = nullptr;
    jobject world_ = nullptr;
    jobject player_ = nullptr;
    bool modern_ = false;
    bool failed_ = true;

    jclass vector_class_ = nullptr;
    jmethodID vector_constructor_ = nullptr;
    std::array<jfieldID, 3> vector_axes_{};
    jmethodID ordinal_ = nullptr;
    jclass context_class_ = nullptr;
    jmethodID context_constructor_ = nullptr;
    jobject collider_ = nullptr;
    jobject fluid_none_ = nullptr;
    jmethodID world_clip_ = nullptr;
    jmethodID hit_type_method_ = nullptr;
    jmethodID hit_point_method_ = nullptr;
    jmethodID hit_face_method_ = nullptr;
    jfieldID hit_type_field_ = nullptr;
    jfieldID hit_point_field_ = nullptr;
    jfieldID hit_face_field_ = nullptr;
    jmethodID hit_cell_ = nullptr;

    jclass cell_class_ = nullptr;
    jmethodID cell_constructor_ = nullptr;
    std::array<jmethodID, 3> cell_axes_{};
    jmethodID block_state_ = nullptr;
    jmethodID state_block_ = nullptr;
    jclass block_class_ = nullptr;
    jmethodID block_id_ = nullptr;

    world_entities::WorldEntityFrame* entities_ = nullptr;
    jfieldID entity_box_ = nullptr;
    jfieldID entity_id_ = nullptr;
    world_entities::Coordinates entity_coordinates_;
    TrajectoryBoundingBoxes boxes_;
};

}
