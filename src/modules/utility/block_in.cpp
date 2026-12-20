#include "block_in.hpp"

namespace opendrip {

Module39::Module39(uint32_t rotation_seed, uint32_t delay_seed) noexcept
    : actions_(rotation_seed), delays_(delay_seed) {}

bool Module39::key(const Module39Options& options, int32_t key, bool was_down, bool pressed) noexcept {
    return state_.handle_key(key, options.activation_key, was_down, pressed);
}

void Module39::reset(const Module39ActionHost& actions) {
    state_.reset();
    targets_.clear_current();
    inventory_.reset();
    actions_.reset(actions);
}

void Module39::advance(bool restore_view) noexcept {
    const auto previous = state_.state();
    state_.advance(restore_view);
    notice_.advance(previous, state_.state());
    targets_.clear_current();
}

double Module39::random_unit() noexcept {
    const double low = static_cast<double>(delays_());
    const double high = static_cast<double>(delays_());
    return (high * 0x1p32 + low) * 0x1p-64;
}

int32_t Module39::random_delay(int32_t setting) noexcept {
    return setting > 0 ? module39_use_delay(setting, random_unit()) : 0;
}

void Module39::phase_one(const Module39Options& options, const Module39ActionFrame& player, bool on_ground,
                         const Module39BlockQueries& blocks, const Module39PhaseOneQueries& targets,
                         const Module39InventoryAccess& access, const Module39ActionHost& actions) {
    const auto version = player.modern ? Module39InventoryVersion::modern : Module39InventoryVersion::legacy;
    const bool active_at_entry = state_.state() >= Module39State::working;
    if (active_at_entry) {
        const auto frame = access.read(access.context, false);
        if (!frame) {
            reset(actions);
            return;
        }
        if (!module39_has_usable_block(version, *frame)) {
            // Self-filled reason-one producer: the active stage lost its usable
            // block, so the client reports the original reason-one body.
            notice_.force(Module39NoticeReason::reason_one);
            reset(actions);
            return;
        }
        bool obstruction_skipped = false;
        const auto outcome = targets_.phase_one(targets, player.position, player.modern, &obstruction_skipped);
        if (obstruction_skipped) {
            notice_.record(Module39NoticeReason::obstruction);
        }
        if (outcome == Module39TargetStep::use) {
            actions_.press_use(actions);
            const int32_t aim = random_delay(options.aim_delay);
            const int32_t post = random_delay(options.post_use_delay);
            if (!targets_.finish_use(aim, post)) {
                advance(options.restore_view);
            }
        } else if (outcome == Module39TargetStep::advance) {
            advance(options.restore_view);
        }
    }
    actions_.stage_one_movement(active_at_entry, options.suppress_movement, actions);
    if (state_.cancellation_pending()) {
        reset(actions);
        return;
    }

    const auto before_dispatch = state_.state();
    if (inventory_.has_pending_restore() &&
        (before_dispatch == Module39State::idle || before_dispatch == Module39State::restoring_view)) {
        const auto slot = inventory_.restore(before_dispatch, access.selected(access.context));
        if (slot) {
            access.select(access.context, *slot);
        }
    }
    const auto dispatch = state_.dispatch_stage_one(on_ground);
    switch (dispatch) {
    case Module39StageOneAction::prepare: {
        if (before_dispatch != Module39State::working && state_.state() == Module39State::working) {
            actions_.begin();
            notice_.begin();
            const int32_t aim = random_delay(options.aim_delay);
            const int32_t post = random_delay(options.post_use_delay);
            inventory_.start(options.speed, options.speed < 75.0f ? random_unit() : 0.0);
            targets_.start(player.position, player.angles, options.orient_to_bed, blocks, aim, post);
            const auto center = targets_.center();
            actions_.center(player.position, center, player.angles.yaw, actions);
            state_.sample_center(player.position[0], player.position[2], center[0], center[2]);
        }
        const auto frame = access.read(access.context, true);
        const auto choice = frame ? inventory_.prepare(version, *frame) : Module39InventoryDecision{};
        if (!choice.ready || (choice.select_slot && !access.select(access.context, *choice.select_slot))) {
            reset(actions);
        }
        break;
    }
    case Module39StageOneAction::update_target:
        if (!targets_.current() && !targets_.select(state_.state() == Module39State::finishing, blocks)) {
            advance(options.restore_view);
        }
        [[fallthrough]];
    case Module39StageOneAction::center: {
        const auto center = targets_.center();
        actions_.center(player.position, center, player.angles.yaw, actions);
        state_.sample_center(player.position[0], player.position[2], center[0], center[2]);
        if (dispatch == Module39StageOneAction::center && state_.centered()) {
            advance(options.restore_view);
        }
        break;
    }
    case Module39StageOneAction::none:
        break;
    }
}

void Module39::phase_four(const Module39Options& options, const Module39ActionFrame& player,
                          const Module39ActionHost& actions) {
    if (!blocks_axe_switch()) {
        return;
    }
    actions_.sample_speed(options.speed);
    const auto& target = targets_.current();
    switch (state_.dispatch_stage_four(target && target->cell != Module39Cell{-1, -1, -1})) {
    case Module39StageFourAction::restore_view:
        if (actions_.restore_view(player, targets_.restore_angles(), actions) == Module39ViewStep::settled) {
            advance(options.restore_view);
        }
        break;
    case Module39StageFourAction::update_view:
        while (target && actions_.update_view(player, *target, targets_.post_use_pending(), actions) ==
               Module39ViewStep::discard_target) {
            if (!targets_.discard()) {
                advance(options.restore_view);
            }
            if (!target) {
                notice_.record(Module39NoticeReason::missed_ray);
                break;
            }
        }
        break;
    case Module39StageFourAction::none:
        break;
    }
}

}
