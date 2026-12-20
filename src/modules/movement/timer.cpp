#include "timer.hpp"

namespace opendrip {

double Module37::hud_factor(const Module37Options& options) const noexcept {
    if (state_.gated || (options.interval_ticks > 0 && !state_.alternate_to_normal)) {
        return 1.0;
    }
    return options.factor;
}

void Module37::set_hud_active(bool active) noexcept {
    state_.hud_color = active ? 0xffdd2222u : 0u;
    state_.hud_accent = active ? 0xffdd9999u : 0u;
}

void Module37::gate(const Module37Host& host) {
    set_hud_active(false);
    disable(host);
    state_.last_alternation = 0;
    state_.gated = true;
}

void Module37::phase_six(const Module37Options& options, const Module37Frame& frame,
                        const Module37Host& host) {
    if (state_.paused) {
        return;
    }
    if (!frame.player_available) {
        state_.saved_factor = 1.0f;
        gate(host);
        return;
    }
    if (options.require_movement &&
        static_cast<float>(host.velocity(host.context, Module37Axis::x)) == 0.0f &&
        static_cast<float>(host.velocity(host.context, Module37Axis::z)) == 0.0f) {
        gate(host);
        return;
    }
    if (options.require_falling &&
        (static_cast<float>(host.velocity(host.context, Module37Axis::y)) >= 0.0f ||
         host.on_ground(host.context))) {
        gate(host);
        return;
    }
    if ((options.require_hurt && host.hurt_time(host.context) == 0) ||
        (options.require_position_trail && !host.position_trail_active(host.context)) ||
        options.factor > 5.0f) {
        gate(host);
        return;
    }
    if (options.interval_ticks <= 0) {
        set_hud_active(true);
        host.set_timer_factor(host.context, options.factor);
        state_.last_alternation = 0;
        state_.gated = false;
        return;
    }
    const uint64_t interval = static_cast<uint64_t>(options.interval_ticks) * 50;
    if (frame.time - state_.last_alternation < interval) {
        return;
    }
    state_.last_alternation = frame.time;
    const float factor = state_.alternate_to_normal ? 1.0f : options.factor;
    state_.alternate_to_normal = !state_.alternate_to_normal;
    host.set_timer_factor(host.context, factor);
    state_.gated = false;
    set_hud_active(state_.alternate_to_normal);
}

void Module37::phase_three(const Module37Options& options, const Module37Frame& frame,
                          const Module37Host& host) {
    if (!frame.player_available || options.pause_key == 0) {
        return;
    }
    if (--state_.pause_poll_remaining > 0) {
        return;
    }
    state_.pause_poll_remaining = 100;
    if (frame.world_available && frame.settings_available &&
        host.key_down(host.context, options.pause_key)) {
        if (state_.saved_factor == Module37State::default_saved_factor) {
            state_.saved_factor = host.timer_factor(host.context);
        }
        if (!state_.paused) {
            state_.paused = true;
            host.set_timer_factor(host.context, 0.001f);
        }
        state_.last_alternation = 0;
        state_.gated = false;
        set_hud_active(true);
    } else if (state_.saved_factor != Module37State::default_saved_factor) {
        host.set_timer_factor(host.context, state_.saved_factor);
        set_hud_active(false);
        state_.saved_factor = Module37State::default_saved_factor;
        state_.last_alternation = 0;
        state_.gated = false;
        state_.paused = false;
    }
}

void Module37::disable(const Module37Host& host) {
    host.set_timer_factor(host.context, 1.0f);
}

}
