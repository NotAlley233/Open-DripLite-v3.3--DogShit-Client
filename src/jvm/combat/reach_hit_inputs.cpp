#include "reach_hit_inputs.hpp"

#include "../settings/friends_target.hpp"
#include "../visual/trajectories_collision.hpp"
#include "../world_entities.hpp"
#include "../../modules/combat/reach_hit.hpp"

#include <new>
#include <stdexcept>

namespace opendrip {
namespace {

using namespace world_entities;

std::optional<float> render_partial_tick(JNIEnv* env, bool modern, jclass client_type, jobject client) {
    const auto field = get_field(env, client_type, modern ? "T" : "Y", modern ? "Lfla$b;" : "Lavl;");
    const auto timer = field ? env->GetObjectField(client, field) : nullptr;
    if (clear_jni_error(env)) {
        return std::nullopt;
    }
    if (!timer) {
        return 1.0f;
    }
    const auto type = checked_jni(env, env->GetObjectClass(timer));
    if (!type) {
        return std::nullopt;
    }
    const auto partial = get_field(env, type, modern ? "d" : "c", "F");
    const auto value = partial ? env->GetFloatField(timer, partial) : 0.0f;
    return clear_jni_error(env) ? std::nullopt : std::optional<float>{value};
}

class ReachHitInputs {
public:
    ReachHitInputs(JNIEnv* env, GameVersion version, jclass client_type, jobject client, jobject local)
        : env_(env), version_(version), modern_(version == GameVersion::modern), client_type_(client_type),
          client_(client), local_(local), lookup_(env, client_type) {}

    bool read_targets(WorldEntityFrame& entities, ReachHitFrame& frame);
    bool read_sprinting(ReachHitFrame& frame) const;
    bool read_geometry(ReachHitFrame& frame, float range);
    std::optional<ReachHitPoint> intersect(const ReachHitBox& bounds, const ReachHitPoint& end);
    bool publish(const ReachHitSelection& selected) const;

    const std::vector<ReachHitTarget>& targets() const { return targets_; }
    bool failed() const { return failed_; }

private:
    bool bind_players();
    bool append(EntitySample& sample);
    bool bind_geometry();
    bool read_ray(ReachHitFrame& frame, float partial, float range);
    bool read_bounds();
    jobject vector(const ReachHitPoint& point) const;

    JNIEnv* env_;
    GameVersion version_;
    bool modern_;
    jclass client_type_;
    jobject client_;
    jobject local_;
    JniClassLookup lookup_;

    jclass entity_type_ = nullptr;
    jclass player_type_ = nullptr;
    Coordinates coordinates_;
    jfieldID yaw_ = nullptr;
    jfieldID age_ = nullptr;
    jfieldID id_ = nullptr;
    jfieldID hurt_ = nullptr;
    jfieldID last_attack_ = nullptr;
    jfieldID dead_ = nullptr;
    jmethodID health_ = nullptr;
    std::vector<ReachHitTarget> targets_;
    std::vector<jobject> retained_;

    jclass vector_type_ = nullptr;
    jclass box_type_ = nullptr;
    jmethodID vector_ctor_ = nullptr;
    jmethodID box_ctor_ = nullptr;
    jmethodID eye_ = nullptr;
    jmethodID look_ = nullptr;
    jmethodID pick_ = nullptr;
    jmethodID distance_ = nullptr;
    jmethodID modern_hit_point_ = nullptr;
    jfieldID legacy_hit_point_ = nullptr;
    jfieldID bounds_ = nullptr;
    CoordinateFields vector_axes_{};
    TrajectoryBoundingBoxes boxes_;
    jobject ray_start_ = nullptr;
    jobject ray_end_ = nullptr;
    bool failed_ = false;
};

bool ReachHitInputs::bind_players() {
    const auto& profile = entity_profile(version_);
    entity_type_ = lookup_.find(profile.entity_type);
    player_type_ = lookup_.find(modern_ ? "coy" : "wn");
    const auto living_type = lookup_.find(modern_ ? "bvi" : "pr");
    if (!entity_type_ || !player_type_ || !living_type || !env_->IsInstanceOf(local_, player_type_)) {
        return false;
    }
    yaw_ = get_field(env_, entity_type_, modern_ ? "aA" : "y", "F");
    age_ = get_field(env_, entity_type_, modern_ ? "af" : "W", "I");
    id_ = get_field(env_, entity_type_, modern_ ? "p" : "c", "I");
    hurt_ = get_field(env_, living_type, modern_ ? "aN" : "au", "I");
    last_attack_ = get_field(env_, living_type, modern_ ? "cc" : "bl", "I");
    health_ = get_method(env_, living_type, modern_ ? "eD" : "bn", "()F");
    dead_ = bind_death_flag(env_, version_, entity_type_, living_type);
    return yaw_ && age_ && id_ && hurt_ && last_attack_ && health_ && dead_ &&
           coordinates_.bind_current(env_, lookup_, entity_type_, profile);
}

bool ReachHitInputs::read_targets(WorldEntityFrame& entities, ReachHitFrame& frame) {
    if (!bind_players() || !coordinates_.current(env_, local_, frame.position)) {
        return false;
    }
    frame.yaw = env_->GetFloatField(local_, yaw_);
    frame.hurt_time = env_->GetIntField(local_, hurt_);
    frame.age = env_->GetIntField(local_, age_);
    frame.last_attack_age = env_->GetIntField(local_, last_attack_);
    return !clear_jni_error(env_) && entities.visit(env_, [this](EntitySample& sample) { return append(sample); });
}

bool ReachHitInputs::append(EntitySample& sample) {
    const auto candidate = sample.entity;
    if (!env_->IsInstanceOf(candidate, player_type_) || env_->IsSameObject(candidate, local_)) {
        return true;
    }
    ReachHitTarget target{};
    if (!sample.current(env_, coordinates_, target.position)) {
        return false;
    }
    target.id = env_->GetIntField(candidate, id_);
    target.hurt_time = env_->GetIntField(candidate, hurt_);
    if (clear_jni_error(env_)) {
        return false;
    }
    const bool dead = env_->GetBooleanField(candidate, dead_) != JNI_FALSE;
    if (clear_jni_error(env_)) {
        return false;
    }
    if (!dead) {
        const auto health = env_->CallFloatMethod(candidate, health_);
        if (clear_jni_error(env_)) {
            return false;
        }
        target.combo_alive = !(health <= 0.0f);
    }
    targets_.push_back(target);
    retained_.push_back(candidate);
    return true;
}

bool ReachHitInputs::read_sprinting(ReachHitFrame& frame) const {
    const auto sprinting = get_method(env_, entity_type_, modern_ ? "cj" : "aw", "()Z");
    if (!sprinting) {
        return false;
    }
    frame.sprinting = env_->CallBooleanMethod(local_, sprinting);
    return !clear_jni_error(env_);
}

bool ReachHitInputs::bind_geometry() {
    vector_type_ = lookup_.find(modern_ ? "fbb" : "aui");
    box_type_ = lookup_.find(modern_ ? "faw" : "aug");
    const auto hit_type = lookup_.find(modern_ ? "faz" : "auh");
    if (!vector_type_ || !box_type_ || !hit_type) {
        return false;
    }
    vector_ctor_ = get_method(env_, vector_type_, "<init>", "(DDD)V");
    box_ctor_ = get_method(env_, box_type_, "<init>", "(DDDDDD)V");
    eye_ = get_method(env_, entity_type_, modern_ ? "m" : "e", modern_ ? "(F)Lfbb;" : "(F)Laui;");
    look_ = get_method(env_, entity_type_, modern_ ? "g" : "d", modern_ ? "(F)Lfbb;" : "(F)Laui;");
    pick_ = get_method(env_, entity_type_, "a", modern_ ? "(DFZ)Lfaz;" : "(DF)Lauh;");
    distance_ = get_method(env_, vector_type_, "f", modern_ ? "(Lfbb;)D" : "(Laui;)D");
    bounds_ = get_field(env_, entity_type_, modern_ ? "aC" : "f", modern_ ? "Lfaw;" : "Laug;");
    if (modern_) {
        modern_hit_point_ = get_method(env_, hit_type, "g", "()Lfbb;");
    } else {
        legacy_hit_point_ = get_field(env_, hit_type, "c", "Laui;");
    }
    return vector_ctor_ && box_ctor_ && eye_ && look_ && pick_ && distance_ && bounds_ &&
           (modern_ ? modern_hit_point_ != nullptr : legacy_hit_point_ != nullptr) &&
           bind_axes(env_, vector_type_, modern_ ? Axes{"d", "e", "f"} : Axes{"a", "b", "c"}, vector_axes_) &&
           boxes_.bind(env_, lookup_, version_, legacy_hit_point_);
}

bool ReachHitInputs::read_ray(ReachHitFrame& frame, float partial, float range) {
    ray_start_ = checked_jni(env_, env_->CallObjectMethod(local_, eye_, partial));
    if (!ray_start_ || !read_axes(env_, ray_start_, vector_axes_, frame.eye)) {
        return false;
    }
    const auto requested_distance = static_cast<double>(range) + 1.5;
    const auto pick_distance = 4.5 > requested_distance ? 4.5 : requested_distance;
    const auto hit = modern_ ? env_->CallObjectMethod(local_, pick_, pick_distance, partial, JNI_FALSE)
                             : env_->CallObjectMethod(local_, pick_, pick_distance, partial);
    if (clear_jni_error(env_)) {
        return false;
    }
    if (hit) {
        const auto point = checked_jni(env_, modern_ ? env_->CallObjectMethod(hit, modern_hit_point_)
                                                     : env_->GetObjectField(hit, legacy_hit_point_));
        if (!point) {
            return false;
        }
        frame.obstacle_distance = env_->CallDoubleMethod(point, distance_, ray_start_);
        if (clear_jni_error(env_)) {
            return false;
        }
    }
    const auto look = checked_jni(env_, env_->CallObjectMethod(local_, look_, partial));
    return look && read_axes(env_, look, vector_axes_, frame.look);
}

bool ReachHitInputs::read_bounds() {
    for (std::size_t index = 0; index < targets_.size(); ++index) {
        const LocalFrame refs(env_, 1);
        if (!refs) {
            return false;
        }
        const auto box = env_->GetObjectField(retained_[index], bounds_);
        if (clear_jni_error(env_)) {
            return false;
        }
        if (box) {
            TrajectoryBounds bounds;
            if (!boxes_.read(box, bounds)) {
                return false;
            }
            targets_[index].bounds = ReachHitBox{bounds.minimum, bounds.maximum};
        }
    }
    return true;
}

bool ReachHitInputs::read_geometry(ReachHitFrame& frame, float range) {
    const auto partial = render_partial_tick(env_, modern_, client_type_, client_);
    return partial && bind_geometry() && read_ray(frame, *partial, range) && read_bounds();
}

jobject ReachHitInputs::vector(const ReachHitPoint& point) const {
    return checked_jni(env_, env_->NewObject(vector_type_, vector_ctor_, point[0], point[1], point[2]));
}

std::optional<ReachHitPoint> ReachHitInputs::intersect(const ReachHitBox& bounds, const ReachHitPoint& end) {
    if (failed_) {
        return std::nullopt;
    }
    // Keep the shared endpoints in the outer frame and release temporary box and hit objects per query.
    if (!ray_end_) {
        ray_end_ = vector(end);
        if (!ray_end_) {
            failed_ = true;
            return std::nullopt;
        }
    }
    const LocalFrame refs(env_, 4);
    const auto& min = bounds.minimum;
    const auto& max = bounds.maximum;
    const auto box = refs ? checked_jni(env_, env_->NewObject(box_type_, box_ctor_, min[0], min[1], min[2],
                                                             max[0], max[1], max[2])) : nullptr;
    const auto intersection = box ? boxes_.intersection(box, ray_start_, ray_end_) : std::nullopt;
    if (!intersection) {
        failed_ = true;
        return std::nullopt;
    }
    if (!*intersection) {
        return std::nullopt;
    }
    ReachHitPoint point;
    failed_ = !read_axes(env_, *intersection, vector_axes_, point);
    return failed_ ? std::nullopt : std::optional<ReachHitPoint>{point};
}

bool ReachHitInputs::publish(const ReachHitSelection& selected) const {
    const auto type = lookup_.find(modern_ ? "fay" : "auh");
    const auto ctor = type ? get_method(env_, type, "<init>", modern_ ? "(Lbum;Lfbb;)V" : "(Lpk;Laui;)V") : nullptr;
    const auto point = ctor ? vector(selected.point) : nullptr;
    if (!point) {
        return false;
    }
    const auto target = retained_[selected.index];
    const auto hit = checked_jni(env_, env_->NewObject(type, ctor, target, point));
    if (!hit) {
        return false;
    }
    const auto crosshair = get_field(env_, client_type_, modern_ ? "w" : "s", modern_ ? "Lfaz;" : "Lauh;");
    const auto pointed = get_field(env_, client_type_, modern_ ? "v" : "i", modern_ ? "Lbum;" : "Lpk;");
    if (crosshair) {
        env_->SetObjectField(client_, crosshair, hit);
        if (clear_jni_error(env_)) {
            return false;
        }
        invalidate_crosshair_sample(env_);
    }
    if (pointed) {
        env_->SetObjectField(client_, pointed, target);
    }
    return !clear_jni_error(env_);
}

}

bool update_reach_host_hit(JNIEnv* env, GameVersion version, jclass client_type, jobject client, jobject local,
                           WorldEntityFrame& entities, const ReachHitPolicy& policy, float sampled_range,
                           const ReachHistory* history, ReachHitState& state) {
    if (!env || !client_type || !client || !local || env->ExceptionCheck()) {
        return false;
    }
    const LocalFrame refs(env, 32);
    if (!refs) {
        return false;
    }
    try {
        ReachHitInputs inputs(env, version, client_type, client, local);
        ReachHitFrame frame{};
        if (!inputs.read_targets(entities, frame)) {
            return false;
        }
        auto options = policy;
        options.modern = version == GameVersion::modern;
        auto next_state = state;
        if (next_state.allow_combo(frame, inputs.targets(), options)) {
            if (options.sprint_only && !inputs.read_sprinting(frame)) {
                return false;
            }
            const auto range = reach_hit_range(sampled_range, options.sprint_only, frame.sprinting);
            if (!inputs.read_geometry(frame, range)) {
                return false;
            }
            const auto selected = select_reach_hit(
                frame, inputs.targets(), options, range, history,
                [&inputs](const ReachHitBox& box, const ReachHitPoint&, const ReachHitPoint& end) {
                    return inputs.intersect(box, end);
                });
            if (inputs.failed() || (selected && !inputs.publish(*selected))) {
                return false;
            }
        }
        state = next_state;
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    } catch (const std::length_error&) {
        return false;
    }
}

}
