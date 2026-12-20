#include "backtrack_selection.hpp"

#include <cmath>

namespace opendrip {
namespace {

double squared_distance(const NativeReadGatePosition& from, const NativeReadGatePosition& to) noexcept {
    const double x = from[0] - to[0];
    const double y = from[1] - to[1];
    const double z = from[2] - to[2];
    return (x * x + y * y) + z * z;
}

float yaw_difference(const NativeReadGateSelectionInputs& inputs, const NativeReadGateCandidate& candidate) noexcept {
    constexpr double pi = 3.141592653589793;
    const double x = candidate.position[0] - inputs.local_position[0];
    const double z = candidate.position[2] - inputs.local_position[2];
    const float candidate_yaw = static_cast<float>(std::atan2(z, x) * 180.0 / pi - 90.0);
    float difference = std::fmod(inputs.local_yaw - candidate_yaw, 360.f);
    if (difference >= 180.f) {
        difference -= 360.f;
    }
    if (difference < -180.f) {
        difference += 360.f;
    }
    return difference;
}

}

NativeReadGateSelection native_read_gate_select(const NativeReadGateSelectionInputs& inputs) noexcept {
    NativeReadGateSelection selection{inputs.target_id, inputs.target_position, false, true};
    // The configured distances are squared as floats before the double comparison.
    const double minimum_squared = inputs.minimum_distance * inputs.minimum_distance;
    const double maximum_squared = inputs.maximum_distance * inputs.maximum_distance;
    for (const auto& candidate : inputs.candidates) {
        if (candidate.dead || candidate.health <= 0.f || candidate.local_player ||
            (inputs.exclude_listed && candidate.listed) || (inputs.exclude_teammates && candidate.teammate) ||
            (inputs.exclude_classified_players && candidate.classified_player) || candidate.hurt_time > 3) {
            continue;
        }

        const double current_squared = squared_distance(inputs.local_position, candidate.position);
        // The original compares the signed angle after wrapping to [-180, 180).
        if (yaw_difference(inputs, candidate) > 60.f || minimum_squared > current_squared ||
            current_squared > maximum_squared) {
            if (candidate.id == selection.target_id) {
                selection.target_id = 0;
            }
            continue;
        }

        selection.candidate_available = true;
        if (selection.target_id == 0) {
            return {candidate.id, candidate.position, candidate.id != 0, true};
        }
        if (candidate.id == selection.target_id) {
            const double previous_squared = squared_distance(inputs.previous_local_position, inputs.target_position);
            const double distance_to_previous_target = squared_distance(inputs.local_position, inputs.target_position);
            const bool movement_gate = !(current_squared > previous_squared && current_squared > distance_to_previous_target);
            return {candidate.id, candidate.position, true, movement_gate};
        }
    }
    return selection;
}

}
