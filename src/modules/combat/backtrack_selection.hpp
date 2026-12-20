#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace opendrip {

using NativeReadGatePosition = std::array<double, 3>;

struct NativeReadGateCandidate {
    std::int32_t id = 0;
    NativeReadGatePosition position{};
    std::int32_t hurt_time = 0;
    float health = 20.f;
    bool dead = false;
    bool local_player = false;
    bool listed = false;
    bool teammate = false;
    bool classified_player = false;
};

struct NativeReadGateSelectionInputs {
    NativeReadGatePosition local_position;
    NativeReadGatePosition previous_local_position;
    float local_yaw;
    float minimum_distance;
    float maximum_distance;
    std::int32_t target_id;
    NativeReadGatePosition target_position;
    bool exclude_listed;
    bool exclude_teammates;
    bool exclude_classified_players;
    const std::vector<NativeReadGateCandidate>& candidates;
};

struct NativeReadGateSelection {
    std::int32_t target_id;
    NativeReadGatePosition target_position;
    bool candidate_available;
    // False lets stage 2 latch the gate when the retained target is moving away.
    bool movement_gate;
};

NativeReadGateSelection native_read_gate_select(const NativeReadGateSelectionInputs& inputs) noexcept;

}
