#include "triggerbot_inputs.hpp"

#include "../visual/radar_colors.hpp"
#include "../visual/trajectories_collision.hpp"
#include "../world_entities.hpp"

#include <limits>

namespace opendrip {
namespace {

using namespace world_entities;

class SecondaryAssociationInputs {
public:
    SecondaryAssociationInputs(JNIEnv* env, GameVersion version, jobject player)
        : env_(env), version_(version), modern_(version == GameVersion::modern), player_(player) {}

    bool bind(const JniClassLookup& lookup);
    bool read_pose(SecondaryAssociationSelectionFrame& frame);
    bool read_candidates(WorldEntityFrame& entities, EntityGroup group,
                         std::vector<SecondaryAssociationCandidate>& candidates);
    SecondaryAssociationBoxQueries queries();
    std::optional<bool> excluded(const JniClassLookup& lookup, jobject entity,
                                 const SecondaryAssociationSelectionOptions& options,
                                 const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster,
                                 const HudPlayerExclusions* exclusions) const;
    EntitySample& retained_entity(jint index) const;
    std::optional<jint> entity_id(EntitySample& sample) const;
    bool failed() const { return failed_; }

private:
    bool append(EntitySample& sample, jobject vehicle, std::vector<SecondaryAssociationCandidate>& candidates);
    SecondaryAssociationBoxHit box_hit(const SecondaryAssociationCandidate& candidate, double margin,
                                       const TrajectoryPosition& start, const TrajectoryPosition& end);
    double distance(const TrajectoryPosition& first, const TrajectoryPosition& second);
    jobject vector(const TrajectoryPosition& point) const;

    JNIEnv* env_;
    GameVersion version_;
    bool modern_;
    jobject player_;
    jclass entity_type_ = nullptr;
    jclass vector_type_ = nullptr;
    jmethodID vector_constructor_ = nullptr;
    CoordinateFields vector_axes_{};
    jmethodID distance_ = nullptr;
    jmethodID eye_ = nullptr;
    jmethodID look_ = nullptr;
    jmethodID ray_ = nullptr;
    jfieldID legacy_hit_point_ = nullptr;
    jmethodID modern_hit_point_ = nullptr;
    jfieldID vehicle_ = nullptr;
    jfieldID entity_bounds_ = nullptr;
    jfieldID entity_id_ = nullptr;
    EntityVitality vitality_;
    TrajectoryBoundingBoxes boxes_;
    std::vector<EntitySample*> retained_entities_;
    bool failed_ = false;
};

bool SecondaryAssociationInputs::bind(const JniClassLookup& lookup) {
    entity_type_ = lookup.find(entity_profile(version_).entity_type);
    const auto living = lookup.find(modern_ ? "bvi" : "pr");
    vector_type_ = lookup.find(modern_ ? "fbb" : "aui");
    const auto hit = lookup.find(modern_ ? "faz" : "auh");
    if (!entity_type_ || !living || !vector_type_ || !hit) {
        return false;
    }

    vector_constructor_ = get_method(env_, vector_type_, "<init>", "(DDD)V");
    distance_ = get_method(env_, vector_type_, "f", modern_ ? "(Lfbb;)D" : "(Laui;)D");
    eye_ = get_method(env_, entity_type_, modern_ ? "m" : "e", modern_ ? "(F)Lfbb;" : "(F)Laui;");
    look_ = get_method(env_, entity_type_, modern_ ? "g" : "d", modern_ ? "(F)Lfbb;" : "(F)Laui;");
    ray_ = get_method(env_, entity_type_, "a", modern_ ? "(DFZ)Lfaz;" : "(DF)Lauh;");
    vehicle_ = get_field(env_, entity_type_, modern_ ? "r" : "m", modern_ ? "Lbum;" : "Lpk;");
    entity_bounds_ = get_field(env_, entity_type_, modern_ ? "aC" : "f", modern_ ? "Lfaw;" : "Laug;");
    entity_id_ = get_field(env_, entity_type_, modern_ ? "p" : "c", "I");
    if (modern_) {
        modern_hit_point_ = get_method(env_, hit, "g", "()Lfbb;");
    } else {
        legacy_hit_point_ = get_field(env_, hit, "c", "Laui;");
    }
    return vector_constructor_ && distance_ && eye_ && look_ && ray_ && vehicle_ && entity_bounds_ && entity_id_ &&
           (modern_ ? modern_hit_point_ != nullptr : legacy_hit_point_ != nullptr) &&
           vitality_.bind(env_, version_, entity_type_, living) &&
           bind_axes(env_, vector_type_, modern_ ? Axes{"d", "e", "f"} : Axes{"a", "b", "c"}, vector_axes_) &&
           boxes_.bind(env_, lookup, version_, legacy_hit_point_);
}

bool SecondaryAssociationInputs::read_pose(SecondaryAssociationSelectionFrame& frame) {
    constexpr float tick = secondary_association_partial_tick;
    constexpr double range = secondary_association_world_ray_range;
    const auto eye = checked_jni(env_, env_->CallObjectMethod(player_, eye_, tick));
    if (!eye || !read_axes(env_, eye, vector_axes_, frame.eye)) {
        return false;
    }
    const auto hit = modern_ ? env_->CallObjectMethod(player_, ray_, range, tick, JNI_FALSE)
                             : env_->CallObjectMethod(player_, ray_, range, tick);
    if (clear_jni_error(env_)) {
        return false;
    }
    if (hit) {
        const auto point = checked_jni(env_, modern_ ? env_->CallObjectMethod(hit, modern_hit_point_)
                                                     : env_->GetObjectField(hit, legacy_hit_point_));
        TrajectoryPosition position;
        if (!point || !read_axes(env_, point, vector_axes_, position)) {
            return false;
        }
        frame.world_ray_point = position;
    }
    const auto look = checked_jni(env_, env_->CallObjectMethod(player_, look_, tick));
    return look && read_axes(env_, look, vector_axes_, frame.look);
}

bool SecondaryAssociationInputs::read_candidates(WorldEntityFrame& entities, EntityGroup group,
                                                 std::vector<SecondaryAssociationCandidate>& candidates) {
    const auto vehicle = env_->GetObjectField(player_, vehicle_);
    return !clear_jni_error(env_) && entities.visit(env_, [&](EntitySample& sample) {
        return append(sample, vehicle, candidates);
    }, group);
}

bool SecondaryAssociationInputs::append(EntitySample& sample, jobject vehicle,
                                       std::vector<SecondaryAssociationCandidate>& candidates) {
    const auto unavailable = sample.unavailable(env_, vitality_);
    if (!unavailable) {
        return false;
    }
    const auto entity = sample.entity;
    if (*unavailable || env_->IsSameObject(entity, player_) || (vehicle && env_->IsSameObject(entity, vehicle))) {
        return true;
    }
    const auto box = sample.bounding_box(env_, entity_bounds_);
    if (!box) {
        return false;
    }
    if (!*box) {
        return true;
    }
    if (candidates.size() >= static_cast<std::size_t>((std::numeric_limits<jint>::max)())) {
        return false;
    }
    SecondaryAssociationCandidate candidate;
    // Use the snapshot index for the geometric pass. Resolve the winner's host ID afterward.
    candidate.id = static_cast<jint>(candidates.size());
    candidate.player = sample.in_group(EntityGroup::players);
    if (!boxes_.read(*box, candidate.bounds.emplace())) {
        return false;
    }
    retained_entities_.push_back(&sample);
    candidates.push_back(candidate);
    return true;
}

SecondaryAssociationBoxQueries SecondaryAssociationInputs::queries() {
    return {
        this,
        [](void* context, const SecondaryAssociationCandidate& candidate, double margin,
           const TrajectoryPosition& start, const TrajectoryPosition& end) {
            return static_cast<SecondaryAssociationInputs*>(context)->box_hit(candidate, margin, start, end);
        },
        [](void* context, const TrajectoryPosition& first, const TrajectoryPosition& second) {
            return static_cast<SecondaryAssociationInputs*>(context)->distance(first, second);
        },
    };
}

jobject SecondaryAssociationInputs::vector(const TrajectoryPosition& point) const {
    return checked_jni(env_, env_->NewObject(vector_type_, vector_constructor_, point[0], point[1], point[2]));
}

SecondaryAssociationBoxHit SecondaryAssociationInputs::box_hit(const SecondaryAssociationCandidate& candidate,
                                                              double margin, const TrajectoryPosition& start,
                                                              const TrajectoryPosition& end) {
    if (failed_) {
        return {};
    }
    const LocalFrame refs(env_, 8);
    if (!refs) {
        failed_ = true;
        return {};
    }
    const auto bounds = retained_entity(candidate.id).bounding_box(env_, entity_bounds_).value_or(nullptr);
    const auto box = bounds ? boxes_.expand(bounds, margin) : std::nullopt;
    const auto eye = box && *box ? vector(start) : nullptr;
    const auto endpoint = eye ? vector(end) : nullptr;
    const auto intersection = endpoint ? boxes_.intersection(*box, eye, endpoint) : std::nullopt;
    const auto inside = intersection ? boxes_.contains(*box, eye) : std::nullopt;
    if (!inside) {
        failed_ = true;
        return {};
    }

    SecondaryAssociationBoxHit hit{std::nullopt, *inside};
    if (*intersection && !*inside) {
        TrajectoryPosition point;
        if (!read_axes(env_, *intersection, vector_axes_, point)) {
            failed_ = true;
            return {};
        }
        hit.intersection = point;
    }
    return hit;
}

double SecondaryAssociationInputs::distance(const TrajectoryPosition& first, const TrajectoryPosition& second) {
    const LocalFrame refs(env_, 2);
    if (!failed_ && refs) {
        const auto a = vector(first);
        const auto b = a ? vector(second) : nullptr;
        if (b) {
            const double value = env_->CallDoubleMethod(a, distance_, b);
            if (!clear_jni_error(env_)) {
                return value;
            }
        }
    }
    failed_ = true;
    return std::numeric_limits<double>::quiet_NaN();
}

std::optional<bool> SecondaryAssociationInputs::excluded(
    const JniClassLookup& lookup, jobject entity, const SecondaryAssociationSelectionOptions& options,
    const OpenDripJvmHudRadarPolicyV1& policy, const HudRadarRosterState& roster,
    const HudPlayerExclusions* exclusions) const {
    const bool team_identity = options.exclude_teammates && policy.match_team_object;
    const bool team_prefix = options.exclude_teammates && policy.match_team_prefix;
    const bool check_name = options.exclude_listed || (options.exclude_classified_players && exclusions);
    HudRadarColors colors;
    if (!colors.bind(env_, lookup, version_, entity_type_, false, team_identity, team_prefix, false, check_name)) {
        return std::nullopt;
    }
    if (options.exclude_listed) {
        const auto membership = colors.memberships(env_, entity, &roster.members, nullptr);
        if (!membership || membership->listed) {
            return membership ? std::optional<bool>{true} : std::nullopt;
        }
    }
    const auto team = colors.same_team(env_, player_, entity, team_identity, team_prefix);
    if (!team || *team) {
        return team;
    }
    if (options.exclude_classified_players && exclusions) {
        const auto membership = colors.memberships(env_, entity, nullptr, exclusions);
        return membership ? std::optional<bool>{membership->excluded} : std::nullopt;
    }
    return false;
}

EntitySample& SecondaryAssociationInputs::retained_entity(jint index) const {
    return *retained_entities_[index];
}

std::optional<jint> SecondaryAssociationInputs::entity_id(EntitySample& sample) const {
    return sample.id(env_, entity_id_);
}

}

std::optional<SecondaryAssociationSelection> read_secondary_association_selection(
    JNIEnv* env, GameVersion version, jclass client_type, WorldEntityFrame& entities, jobject player,
    const SecondaryAssociationSelectionOptions& options, const OpenDripJvmHudRadarPolicyV1& policy,
    const HudRadarRosterState& roster, const HudPlayerExclusions* exclusions) {
    if (!env || !client_type || !player || env->ExceptionCheck()) {
        return std::nullopt;
    }
    const LocalFrame refs(env, 40);
    if (!refs) {
        return std::nullopt;
    }
    const JniClassLookup lookup(env, client_type);
    SecondaryAssociationInputs inputs(env, version, player);
    SecondaryAssociationSelectionFrame frame;
    auto& candidates = options.living_entities ? frame.living : frame.players;
    const auto group = options.living_entities ? EntityGroup::living : EntityGroup::players;
    if (!inputs.bind(lookup) || !inputs.read_pose(frame) || !inputs.read_candidates(entities, group, candidates)) {
        return std::nullopt;
    }
    auto geometry_options = options;
    geometry_options.modern = version == GameVersion::modern;
    geometry_options.exclude_listed = false;
    geometry_options.exclude_teammates = false;
    geometry_options.exclude_classified_players = false;
    auto selection = select_secondary_association(geometry_options, frame, inputs.queries());
    if (inputs.failed()) {
        return std::nullopt;
    }
    if (!selection.candidate_id) {
        return selection;
    }
    auto& winner = inputs.retained_entity(*selection.candidate_id);
    if (candidates[*selection.candidate_id].player) {
        const auto reject = inputs.excluded(lookup, winner.entity, options, policy, roster, exclusions);
        if (!reject) {
            return std::nullopt;
        }
        if (*reject) {
            selection.candidate_id.reset();
            return selection;
        }
    }
    selection.candidate_id = inputs.entity_id(winner);
    return selection.candidate_id ? std::optional(selection) : std::nullopt;
}

}
