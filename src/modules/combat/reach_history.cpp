#include "reach_history.hpp"

#include <cstddef>

namespace opendrip {

namespace {

double distance_squared(const ReachHistoryPoint& left, const ReachHistoryPoint& right) {
    const double dx = left[0] - right[0];
    const double dy = left[1] - right[1];
    const double dz = left[2] - right[2];
    return (dx * dx + dy * dy) + dz * dz;
}

}

void ReachHistory::sample(const ReachHistoryPoint& local, const std::vector<ReachHistoryCandidate>& candidates,
                          float range, int32_t length, bool reset_when_approaching, bool require_chase) {
    if (length <= 0) {
        reset();
        return;
    }
    const auto capacity = static_cast<std::size_t>(length) + 1;
    const double radius = static_cast<double>(range) * 3.0;
    const double limit = radius * radius;
    for (const auto& candidate : candidates) {
        const auto distance = distance_squared(local, candidate.position);
        if (distance > limit) {
            continue;
        }
        auto& record = records_[candidate.id];
        record.observed = true;
        auto& positions = record.positions;
        if (reset_when_approaching && !positions.empty() &&
            distance_squared(previous_local_, positions.back()) >= distance) {
            positions.clear();
        }
        const auto previous_distance = record.previous_distance_squared;
        record.previous_distance_squared = distance;
        if (require_chase && !positions.empty() && previous_distance && distance >= *previous_distance) {
            continue;
        }
        positions.push_back(candidate.position);
        if (positions.size() > capacity) {
            positions.erase(positions.begin(), positions.begin() + (positions.size() - capacity));
        }
    }
    for (auto entry = records_.begin(); entry != records_.end();) {
        if (entry->second.observed) {
            entry->second.observed = false;
            ++entry;
        } else {
            entry = records_.erase(entry);
        }
    }
    previous_local_ = local;
}

void ReachHistory::reset() noexcept {
    clear();
    previous_local_ = {};
}

const std::vector<ReachHistoryPoint>* ReachHistory::find(int32_t entity_id) const {
    const auto entry = records_.find(entity_id);
    return entry == records_.end() ? nullptr : &entry->second.positions;
}

}
