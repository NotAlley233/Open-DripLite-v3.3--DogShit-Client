#pragma once

#include "backtrack_selection.hpp"

#include <cstdint>
#include <vector>

namespace opendrip {

struct NativeReadGatePolicy {
    int32_t hold_millis = 0;
    float minimum_distance = 0.0f;
    float maximum_distance = 0.0f;
    bool require_weapon = false;
    bool require_recent_attack = false;
    bool count_secondary_activity = false;
    bool exclude_listed = false;
    bool exclude_teammates = false;
    bool exclude_classified_players = false;
};

struct NativeReadGateFrame {
    bool ready = false;
    bool holds_weapon = false;
    bool attack_button_down = false;
    uint64_t frame_millis = 0;
    uint64_t secondary_activity_millis = 0;
    NativeReadGatePosition local_position{};
    float local_yaw = 0.0f;
    std::vector<NativeReadGateCandidate> candidates;
};

struct NativeReadGateSnapshot {
    bool active = false;
    int32_t tracked_id = 0;
    uint64_t start_millis = 0;
    int32_t inactive_updates = 0;
    NativeReadGatePosition target_position{};
    NativeReadGatePosition previous_local_position{};
};

class NativeReadGate {
public:
    void stage2(const NativeReadGatePolicy& policy, const NativeReadGateFrame& frame) noexcept;
    void stage3(const NativeReadGatePolicy& policy, uint64_t frame_millis) noexcept;
    bool query(bool input_allowed) const noexcept { return input_allowed && state_.active; }
    const NativeReadGateSnapshot& snapshot() const noexcept { return state_; }
    void reset() noexcept { state_ = {}; }

private:
    void clear_activity() noexcept;

    NativeReadGateSnapshot state_;
};

}
