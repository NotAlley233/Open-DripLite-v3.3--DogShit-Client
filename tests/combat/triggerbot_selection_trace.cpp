#include "modules/combat/triggerbot_selection.hpp"

#include <cmath>
#include <iomanip>
#include <iostream>

namespace {

using namespace opendrip;

struct BoxTrace {
    std::size_t count = 0;
    TrajectoryPosition endpoint{};
    double margin = 0;
    bool modern = false;
};

SecondaryAssociationBoxHit box_query(void* context, const SecondaryAssociationCandidate& candidate,
                                     double margin, const TrajectoryPosition& eye, const TrajectoryPosition& end) {
    auto& trace = *static_cast<BoxTrace*>(context);
    ++trace.count;
    trace.endpoint = end;
    trace.margin = margin;
    const auto& box = *candidate.bounds;
    const double minimum = box.minimum[0] - margin;
    const double maximum = box.maximum[0] + margin;
    if (minimum < eye[0] && eye[0] < maximum) {
        return {std::nullopt, true};
    }
    if (eye[0] <= minimum && minimum <= end[0]) {
        return {TrajectoryPosition{minimum, eye[1], eye[2]}, false};
    }
    return {};
}

double point_distance(void* context, const TrajectoryPosition& a, const TrajectoryPosition& b) {
    const double dx = a[0] - b[0];
    const double dy = a[1] - b[1];
    const double dz = a[2] - b[2];
    const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    return static_cast<BoxTrace*>(context)->modern ? distance : static_cast<float>(distance);
}

void read_candidates(std::vector<SecondaryAssociationCandidate>& list, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        SecondaryAssociationCandidate candidate;
        unsigned flags;
        double minimum, maximum;
        std::cin >> candidate.id >> candidate.health >> flags >> minimum >> maximum;
        if (flags & 1) {
            candidate.bounds = TrajectoryBounds{{minimum, -1, -1}, {maximum, 1, 1}};
        }
        candidate.dead = flags & 2;
        candidate.local_player = flags & 4;
        candidate.local_vehicle = flags & 8;
        candidate.player = flags & 16;
        candidate.listed = flags & 32;
        candidate.teammate = flags & (64 | 128);
        candidate.classified_player = flags & 256;
        list.push_back(candidate);
    }
}

}

int main() {
    using namespace opendrip;
    SecondaryAssociationSelectionOptions options;
    std::size_t players, living;
    bool block_ray;
    std::cout << std::setprecision(17);
    while (std::cin >> options.modern >> options.living_entities >> options.use_reach >> options.reach
                    >> options.expand_bounds >> options.bounds_margin >> options.range_extension
                    >> options.exclude_listed >> options.exclude_teammates >> options.exclude_classified_players
                    >> players >> living >> block_ray) {
        SecondaryAssociationSelectionFrame frame;
        TrajectoryPosition block{};
        for (auto& axis : frame.eye) {
            std::cin >> axis;
        }
        for (auto& axis : frame.look) {
            std::cin >> axis;
        }
        for (auto& axis : block) {
            std::cin >> axis;
        }
        if (block_ray) {
            frame.world_ray_point = block;
        }
        read_candidates(frame.players, players);
        read_candidates(frame.living, living);
        BoxTrace trace;
        trace.modern = options.modern;
        const auto result = select_secondary_association(options, frame, {&trace, box_query, point_distance});
        std::cout << result.candidate_id.value_or(-1) << ' ' << result.exceeds_base_range << ' ' << trace.count;
        for (const auto axis : trace.endpoint) {
            std::cout << ' ' << axis;
        }
        std::cout << ' ' << trace.margin << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
