#pragma once

#include "../visual/trajectories.hpp"

namespace opendrip {

struct SecondaryAssociationSelectionOptions {
    bool modern = false;
    bool living_entities = false;
    bool entities_only = false;
    bool use_reach = false;
    float reach = 3.f;
    bool expand_bounds = false;
    float bounds_margin = 0.f;
    std::int32_t range_extension = 0;
    bool exclude_listed = false;
    bool exclude_teammates = false;
    bool exclude_classified_players = false;
};

struct SecondaryAssociationCandidate {
    std::int32_t id = -1;
    std::optional<TrajectoryBounds> bounds;
    float health = 20.f;
    bool dead = false;
    bool local_player = false;
    bool local_vehicle = false;
    bool player = false;
    bool listed = false;
    bool teammate = false;
    bool classified_player = false;
};

struct SecondaryAssociationSelectionFrame {
    TrajectoryPosition eye{};
    TrajectoryPosition look{};
    // The host ray's hit vector, including a miss vector if supplied by the host.
    std::optional<TrajectoryPosition> world_ray_point;
    std::vector<SecondaryAssociationCandidate> players;
    std::vector<SecondaryAssociationCandidate> living;
};

struct SecondaryAssociationBoxHit {
    std::optional<TrajectoryPosition> intersection;
    bool contains_eye = false;
};

struct SecondaryAssociationBoxQueries {
    void* context = nullptr;
    SecondaryAssociationBoxHit (*box)(void*, const SecondaryAssociationCandidate&, double margin,
                                      const TrajectoryPosition& eye, const TrajectoryPosition& end) = nullptr;
    double (*distance)(void*, const TrajectoryPosition&, const TrajectoryPosition&) = nullptr;
};

inline constexpr double secondary_association_world_ray_range = 4.5;
inline constexpr float secondary_association_partial_tick = 1.f;

struct SecondaryAssociationSelection {
    std::optional<std::int32_t> candidate_id;
    bool exceeds_base_range = false;
};

SecondaryAssociationSelection select_secondary_association(const SecondaryAssociationSelectionOptions& options,
                                                            const SecondaryAssociationSelectionFrame& frame,
                                                            const SecondaryAssociationBoxQueries& queries);

}
