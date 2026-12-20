#include "block_in_interlock.hpp"

namespace opendrip {

bool Module39Interlock::handle_key(int32_t key, int32_t activation_key, bool was_down, bool pressed) noexcept {
    if (key == activation_key && pressed && !was_down) {
        if (state_ == Module39State::idle) {
            start_requested_ = true;
        } else {
            cancel_requested_ = true;
        }
        return false;
    }
    constexpr int32_t left_mouse_button = 1;
    return key == left_mouse_button && blocks_axe_switch();
}

bool Module39Interlock::begin_stage(Module39Stage stage, bool frame_allows_interaction, bool eligible) noexcept {
    if (!frame_allows_interaction || (stage == Module39Stage::one && state_ >= Module39State::working && !eligible)) {
        reset();
        return false;
    }
    return true;
}

Module39StageOneAction Module39Interlock::dispatch_stage_one(bool on_ground) noexcept {
    if (state_ != Module39State::idle && cancel_requested_) {
        reset();
        return Module39StageOneAction::none;
    }
    switch (state_) {
    case Module39State::idle:
        if (!start_requested_) {
            return Module39StageOneAction::none;
        }
        if (!on_ground) {
            state_ = Module39State::waiting_for_ground;
            return Module39StageOneAction::none;
        }
        [[fallthrough]];
    case Module39State::waiting_for_ground:
        if (on_ground) {
            state_ = Module39State::working;
            start_requested_ = false;
            cancel_requested_ = false;
            centered_ = false;
        }
        return Module39StageOneAction::prepare;
    case Module39State::working:
    case Module39State::finishing:
        return Module39StageOneAction::update_target;
    case Module39State::centering:
        return Module39StageOneAction::center;
    case Module39State::restoring_view:
        return Module39StageOneAction::none;
    }
    return Module39StageOneAction::none;
}

Module39StageFourAction Module39Interlock::dispatch_stage_four(bool target_changed) const noexcept {
    if (state_ == Module39State::restoring_view) {
        return Module39StageFourAction::restore_view;
    }
    if (blocks_axe_switch() && target_changed) {
        return Module39StageFourAction::update_view;
    }
    return Module39StageFourAction::none;
}

void Module39Interlock::sample_center(double player_x, double player_z, int32_t block_x, int32_t block_z) noexcept {
    const double delta_x = player_x - (static_cast<double>(block_x) + 0.5);
    const double delta_z = player_z - (static_cast<double>(block_z) + 0.5);
    if (delta_x >= -0.2 && delta_x <= 0.2 && delta_z >= -0.2 && delta_z <= 0.2) {
        centered_ = true;
    }
}

void Module39Interlock::advance(bool restore_view) noexcept {
    switch (state_) {
    case Module39State::idle:
    case Module39State::waiting_for_ground:
        break;
    case Module39State::working:
        state_ = centered_ ? Module39State::finishing : Module39State::centering;
        break;
    case Module39State::centering:
        state_ = Module39State::finishing;
        break;
    case Module39State::finishing:
        state_ = restore_view ? Module39State::restoring_view : Module39State::idle;
        break;
    case Module39State::restoring_view:
        state_ = Module39State::idle;
        break;
    }
}

void Module39Interlock::reset() noexcept {
    *this = {};
}

}
