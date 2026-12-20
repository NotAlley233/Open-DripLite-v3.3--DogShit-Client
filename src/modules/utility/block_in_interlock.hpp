#pragma once

#include <cstdint>

namespace opendrip {

enum class Module39State : uint8_t {
    idle,
    waiting_for_ground,
    working,
    centering,
    finishing,
    restoring_view,
};

enum class Module39Stage { one, four };
enum class Module39StageOneAction { none, prepare, update_target, center };
enum class Module39StageFourAction { none, update_view, restore_view };

// State consumed by module #8. The caller supplies the results of the host
// frame, inventory, target and rotation operations that drive transitions.
class Module39Interlock {
public:
    bool handle_key(int32_t key, int32_t activation_key, bool was_down, bool pressed) noexcept;
    // Eligibility is consulted only during stage 1 once work has started.
    bool begin_stage(Module39Stage stage, bool frame_allows_interaction, bool eligible) noexcept;

    // Stage 1 selects an action after the active operation has run. That
    // operation can call advance() before this dispatch reads the state.
    Module39StageOneAction dispatch_stage_one(bool on_ground) noexcept;
    Module39StageFourAction dispatch_stage_four(bool target_changed) const noexcept;

    void sample_center(double player_x, double player_z, int32_t block_x, int32_t block_z) noexcept;
    void advance(bool restore_view) noexcept;
    void reset() noexcept;

    Module39State state() const noexcept { return state_; }
    bool centered() const noexcept { return centered_; }
    bool cancellation_pending() const noexcept { return state_ != Module39State::idle && cancel_requested_; }
    bool blocks_axe_switch() const noexcept { return state_ != Module39State::idle; }

private:
    Module39State state_ = Module39State::idle;
    bool start_requested_ = false;
    bool cancel_requested_ = false;
    bool centered_ = false;
};

}
