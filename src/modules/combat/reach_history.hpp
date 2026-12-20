#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace opendrip {

using ReachHistoryPoint = std::array<double, 3>;

struct ReachHistoryCandidate {
    int32_t id;
    ReachHistoryPoint position;
};

class ReachHistory {
public:
    void sample(const ReachHistoryPoint& local, const std::vector<ReachHistoryCandidate>& candidates,
                float range, int32_t length, bool reset_when_approaching, bool require_chase = false);
    void clear() noexcept { records_.clear(); }
    void reset() noexcept;
    const std::vector<ReachHistoryPoint>* find(int32_t entity_id) const;
    bool empty() const noexcept { return records_.empty(); }

private:
    struct Record {
        std::vector<ReachHistoryPoint> positions;
        std::optional<double> previous_distance_squared;
        bool observed = false;
    };

    ReachHistoryPoint previous_local_{};
    std::unordered_map<int32_t, Record> records_;
};

}
