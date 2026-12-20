#include "auto_clicker.hpp"

#include <cstddef>

namespace opendrip {
namespace {

constexpr auto left = Module7Button::left;
constexpr auto right = Module7Button::right;

Module7HeldItem held_item(const Module7Host& host) {
    return host.held_item ? host.held_item(host.context) : Module7HeldItem::empty;
}

bool right_eligible(const Module7Options& options, const Module7State& state, const Module7Host& host) {
    if (!state.interactable || options.right_mode == 0 ||
        (options.require_right_down && !state.right.physical_down) || held_item(host) != Module7HeldItem::strict_weapon) {
        return false;
    }
    return !options.hold_to_mine || !host.block_hit || !host.block_hit(host.context);
}

void post_button(Module7Button button, bool pressed, const Module7Host& host) {
    if (button == right && host.right_button_filter && host.right_button_filter(host.context) == 4) {
        return;
    }
    if (host.post_button) {
        host.post_button(host.context, button, pressed);
    }
}

bool is_due(const Module7Cadence& cadence, Module7Button button, uint64_t now) noexcept {
    const auto& interval = cadence.intervals[static_cast<std::size_t>(button)];
    return interval.start + interval.delay <= now;
}

int32_t draw_right_threshold(const Module7CadenceSources& sources) {
    const double threshold = 2.0 * sources.unit(sources.context) + 7.0;
    if (threshold >= 8.0 && threshold < 0x1p31) {
        return threshold < 9.0 ? 8 : 9;
    }
    return 7;
}

}

void Module7::phase_five(const Module7Options& options, const Module7PhaseFiveFrame& frame, const Module7Host& host,
                         const Module7Sources& sources) {
    const auto& clock = sources.cadence;
    if (!clock.millis || !clock.unit || !clock.rate_mix || !clock.hold_fraction) {
        return;
    }

    if (!eligible(options, frame, host)) {
        restore_both(host);
        reschedule(right, state_.right.effective_down, options.right_rate, options, clock);
        if (state_.container_open) {
            reschedule(left, false, options.fast_container_click ? 100.0f : 30.0f, options, clock);
        } else {
            reschedule(left, state_.left.effective_down, options.left_rate, options, clock);
        }
        clear_right_target();
        state_.mining = false;
        phase_one_.clear_waiting_for_fall();
        return;
    }

    const auto target = host.nearest_target ? host.nearest_target(host.context) : std::nullopt;
    update_target_flags(options, target);
    if (is_due(cadence_, left, clock.millis(clock.context))) {
        handle_left(options, frame, host, clock);
    }
    if (!right_eligible(options, state_, host)) {
        restore(right, host);
        reschedule(right, state_.right.effective_down, options.right_rate, options, clock);
        return;
    }

    const auto right_now = clock.millis(clock.context);
    if (options.right_mode == 2) {
        if (!right_target_allows(target, clock)) {
            post_and_reschedule(right, false, options, host, clock);
            state_.right.effective_down = false;
            return;
        }
    } else {
        clear_right_target();
        if (!is_due(cadence_, right, right_now)) {
            return;
        }
    }
    state_.right.effective_down = !state_.right.effective_down;
    post_and_reschedule(right, state_.right.effective_down, options, host, clock);
}

bool Module7::eligible(const Module7Options& options, const Module7PhaseFiveFrame& frame, const Module7Host& host) {
    state_.left.physical_down = frame.left_down;
    state_.right.physical_down = frame.right_down;
    if (!state_.initialized) {
        state_.initialized = true;
        state_.left.effective_down = frame.left_down;
        state_.right.effective_down = frame.right_down;
        return false;
    }
    if (!frame.has_local_player || !frame.has_world || !frame.has_settings) {
        return false;
    }

    state_.container_open = frame.container_open;
    state_.interactable = frame.interactable;
    if (!frame.left_down) {
        return false;
    }
    if (frame.container_open && options.shift_container_click) {
        return frame.shift_down;
    }
    if (!frame.interactable || !options.weapon_only) {
        return frame.interactable;
    }

    const auto item = held_item(host);
    if (item == Module7HeldItem::empty) {
        return false;
    }
    const bool strict_weapon = item == Module7HeldItem::strict_weapon;
    if ((!strict_weapon || options.right_mode == 0) &&
        (!host.remaining_use_ticks || host.remaining_use_ticks(host.context) > 0)) {
        return false;
    }
    return strict_weapon || item == Module7HeldItem::weapon;
}

void Module7::update_target_flags(const Module7Options& options, const std::optional<Module7Target>& target) noexcept {
    if (options.cadence.mode == 1 || state_.container_open || !target) {
        state_.nearby = false;
        state_.target_hurt = false;
        return;
    }

    constexpr float base_radius = 4.5f;
    const float configured_radius = options.reach + 1.5f;
    const float radius = !options.extended_reach || configured_radius < base_radius ? base_radius : configured_radius;
    state_.nearby = static_cast<double>(radius * radius) >= target->distance_squared;
    state_.target_hurt = state_.target_hurt || target->hurt_time > 3;
    if (state_.nearby && !state_.target_hurt && !cadence_.last_run_nearby) {
        cadence_.remaining = 0;
    }
}

void Module7::clear_right_target() noexcept {
    state_.right_target_id = -1;
    state_.right_target_threshold = -1;
    state_.right_target_hurt_time = -1;
}

bool Module7::right_target_allows(const std::optional<Module7Target>& target, const Module7CadenceSources& sources) {
    if (state_.right_target_threshold == -1) {
        state_.right_target_threshold = draw_right_threshold(sources);
    }
    if (!target) {
        state_.right_target_id = -1;
        return false;
    }
    if (target->id == state_.right_target_id) {
        if (target->hurt_time < 5) {
            state_.right_target_id = -1;
        }
        return false;
    }
    const auto difference = static_cast<int64_t>(target->hurt_time) - state_.right_target_threshold;
    if (difference < -1 || difference > 1) {
        return false;
    }

    state_.right_target_threshold = draw_right_threshold(sources);
    state_.right_target_hurt_time = target->hurt_time;
    state_.right_target_id = target->id;
    return true;
}

void Module7::handle_left(const Module7Options& options, const Module7PhaseFiveFrame& frame, const Module7Host& host,
                          const Module7CadenceSources& sources) {
    if (options.hold_to_mine && state_.interactable) {
        if (host.mining && host.mining(host.context)) {
            state_.mining = true;
            return;
        }
        if (host.block_hit && host.block_hit(host.context)) {
            if (!state_.mining) {
                const bool pressed = !state_.left.effective_down;
                state_.mining = pressed;
                post_and_reschedule(left, pressed, options, host, sources);
                state_.left.effective_down = pressed;
            }
            return;
        }
    }

    state_.mining = false;
    if (state_.container_open) {
        handle_container(options, frame, host, sources);
        return;
    }
    if (options.wait_for_fall && !state_.left.effective_down) {
        const auto cycle = phase_one_.state().hurt_cycle;
        if (cycle == Module7HurtCycle::reset) {
            phase_one_.clear_hurt_cycle_flags();
        }
        if (cycle != Module7HurtCycle::fall_latched) {
            return;
        }
    }
    state_.left.effective_down = !state_.left.effective_down;
    post_and_reschedule(left, state_.left.effective_down, options, host, sources);
}

void Module7::handle_container(const Module7Options& options, const Module7PhaseFiveFrame& frame, const Module7Host& host,
                               const Module7CadenceSources& sources) {
    const auto slot = frame.container_shift_down && host.container_slot ? host.container_slot(host.context) : std::nullopt;
    if (slot && *slot != state_.container_slot) {
        post_and_reschedule(left, true, options, host, sources);
        state_.left.effective_down = true;
    }

    const float rate = options.fast_container_click ? 100.0f : slot ? 30.0f : 20.0f;
    reschedule(left, false, rate, options, sources);
    state_.container_slot = slot.value_or(-1);
}

void Module7::restore(Module7Button button, const Module7Host& host) {
    auto& key = button == left ? state_.left : state_.right;
    if (!state_.interactable || key.restored) {
        return;
    }
    key.restored = true;
    if (key.effective_down != key.physical_down) {
        post_button(button, key.physical_down, host);
        key.effective_down = key.physical_down;
    }
}

void Module7::restore_both(const Module7Host& host) {
    if (state_.interactable) {
        restore(left, host);
        restore(right, host);
        state_.container_slot = -1;
    }
}

void Module7::deactivate(const Module7Host& host) {
    restore_both(host);
    state_.initialized = false;
}

void Module7::reschedule(Module7Button button, bool pressed, float rate, const Module7Options& options,
                         const Module7CadenceSources& sources) {
    const Module7CadenceInputs inputs{state_.container_open, state_.nearby, state_.target_hurt,
                                    phase_one_.state().attack_delay_gate};
    cadence_.reschedule(button, pressed, rate, options.cadence, inputs, sources);
}

void Module7::post_and_reschedule(Module7Button button, bool pressed, const Module7Options& options, const Module7Host& host,
                                  const Module7CadenceSources& sources) {
    post_button(button, pressed, host);
    auto& key = button == left ? state_.left : state_.right;
    const float rate = button == left ? options.left_rate : options.right_rate;
    reschedule(button, key.effective_down, rate, options, sources);
    key.restored = false;
}

}
