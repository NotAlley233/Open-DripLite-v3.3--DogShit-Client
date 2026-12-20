#include "backtrack.hpp"

namespace opendrip {

void NativeReadGate::clear_activity() noexcept {
    state_.tracked_id = 0;
    state_.start_millis = 0;
    state_.active = false;
}

void NativeReadGate::stage2(const NativeReadGatePolicy& policy, const NativeReadGateFrame& frame) noexcept {
    if (!frame.ready || (policy.require_weapon && !frame.holds_weapon)) {
        reset();
        return;
    }
    if (frame.attack_button_down || (policy.count_secondary_activity &&
        frame.frame_millis - frame.secondary_activity_millis <= 200)) {
        state_.inactive_updates = 0;
    }
    if (policy.require_recent_attack && state_.inactive_updates++ >= 2) {
        reset();
        return;
    }

    const auto selection = native_read_gate_select({
        frame.local_position, state_.previous_local_position, frame.local_yaw,
        policy.minimum_distance, policy.maximum_distance, state_.tracked_id, state_.target_position,
        policy.exclude_listed, policy.exclude_teammates, policy.exclude_classified_players, frame.candidates,
    });
    state_.tracked_id = selection.target_id;
    state_.target_position = selection.target_position;
    state_.previous_local_position = frame.local_position;
    if (!selection.candidate_available || state_.tracked_id == 0) {
        if (state_.active) {
            clear_activity();
        }
    } else if (!selection.movement_gate && !state_.active) {
        state_.start_millis = frame.frame_millis;
        state_.active = true;
    }
}

void NativeReadGate::stage3(const NativeReadGatePolicy& policy, uint64_t frame_millis) noexcept {
    const auto duration = static_cast<uint64_t>(static_cast<int64_t>(policy.hold_millis));
    if (state_.active && state_.start_millis + duration < frame_millis) {
        clear_activity();
    }
}

}
