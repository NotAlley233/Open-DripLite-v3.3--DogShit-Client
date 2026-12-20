#include "triggerbot_selection.hpp"

namespace opendrip {
namespace {

bool excluded(const SecondaryAssociationSelectionOptions& options, const SecondaryAssociationCandidate& candidate) {
    return candidate.player &&
           ((options.exclude_listed && candidate.listed) ||
            (options.exclude_teammates && candidate.teammate) ||
            (options.exclude_classified_players && candidate.classified_player));
}

}

SecondaryAssociationSelection select_secondary_association(const SecondaryAssociationSelectionOptions& options,
                                                            const SecondaryAssociationSelectionFrame& frame,
                                                            const SecondaryAssociationBoxQueries& queries) {
    if (!queries.box || !queries.distance) {
        return {};
    }

    constexpr float minimum_reach = 3.f;
    // MAXSS returns its second operand for an unordered comparison.
    const float base_reach = options.use_reach && !(minimum_reach > options.reach) ? options.reach : minimum_reach;
    float ray_range = base_reach + (options.range_extension > 0 ? 0.2f : 0.f);
    float block_limit = frame.world_ray_point
        ? static_cast<float>(queries.distance(queries.context, *frame.world_ray_point, frame.eye))
        : ray_range;
    if (options.modern) {
        ray_range *= ray_range;
        block_limit *= block_limit;
    }

    TrajectoryPosition endpoint;
    for (std::size_t axis = 0; axis < endpoint.size(); ++axis) {
        endpoint[axis] = frame.eye[axis] + static_cast<float>(frame.look[axis] * ray_range);
    }
    float margin = options.use_reach && options.expand_bounds ? options.bounds_margin : 0.f;
    if (!options.modern) {
        margin += 0.1f;
    }

    const auto& candidates = options.living_entities ? frame.living : frame.players;
    const SecondaryAssociationCandidate* selected = nullptr;
    float nearest = ray_range;
    for (const auto& candidate : candidates) {
        if (candidate.dead || candidate.health <= 0.f || candidate.local_player ||
            candidate.local_vehicle || !candidate.bounds ||
            (options.entities_only && candidate.player)) {
            continue;
        }
        const auto hit = queries.box(queries.context, candidate, margin, frame.eye, endpoint);
        if (hit.contains_eye && nearest >= 0.f) {
            selected = &candidate;
            nearest = 0.f;
        } else if (!hit.contains_eye && hit.intersection) {
            const auto distance = queries.distance(queries.context, frame.eye, *hit.intersection);
            if (nearest == 0.f || nearest > distance) {
                selected = &candidate;
                nearest = static_cast<float>(distance);
            }
        }
    }
    if (!selected || nearest >= block_limit) {
        return {};
    }

    const bool exceeds_base_range = nearest > base_reach * base_reach;
    return {excluded(options, *selected) ? std::nullopt : std::optional(selected->id), exceeds_base_range};
}

}
