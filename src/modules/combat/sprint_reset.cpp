#include "sprint_reset.hpp"

#include "../movement/sprint.hpp"

#include <algorithm>

namespace opendrip {

bool Module1::eligible(const Module1Options& options, const Module1Host& host) {
    if (!host.interactable || !host.sprinting(host.context) || !host.forward_key_state(host.context) ||
        (options.require_held_weapon && !host.held_weapon(host.context))) {
        return false;
    }
    const auto hit = host.target(host.context);
    if (!hit) {
        return false;
    }
    if (hit->target_hurt_time > last_target_hurt_time_) {
        latched_hit_ = false;
    }
    last_target_hurt_time_ = hit->target_hurt_time;
    const auto elapsed = static_cast<uint32_t>(hit->age) - static_cast<uint32_t>(hit->last_attack_age);
    if (elapsed >= 3u && elapsed < 0x80000000u) {
        if (elapsed >= 16u) {
            latched_hit_ = false;
        }
        return false;
    }
    if (latched_hit_) {
        return false;
    }
    latched_hit_ = true;
    return true;
}

uint64_t Module1::sample_delay(int32_t millis) {
    const double low = static_cast<double>(random_());
    const double high = static_cast<double>(random_());
    const double unit = (high * 4294967296.0 + low) * 0x1p-64;
    const float multiplier = std::clamp(static_cast<float>(unit * 0.75 + 0.75), 0.75f, 1.5f);
    return static_cast<uint64_t>(static_cast<int64_t>(static_cast<float>(millis) * multiplier));
}

void Module1::phase_one(const Module1Options& options, const Module1Host& host, Module35& sprint) {
    constexpr Module39Binding bindings[]{Module39Binding::forward, Module39Binding::back,
                                         Module39Binding::sneak, Module39Binding::sprint};
    if (options.mode < 0 || options.mode > 3) {
        return;
    }
    const bool sprint_mode = options.mode == 3;
    const auto binding = bindings[options.mode];
    switch (state_) {
    case State::idle: {
        if (!eligible(options, host)) {
            return;
        }
        const auto delay = sample_delay(options.delay_millis);
        const auto duration = sprint_mode ? 0 : sample_delay(options.duration_millis);
        trigger_millis_ = host.now_millis(host.context) + delay;
        if (!sprint_mode) {
            finish_millis_ = host.now_millis(host.context) + delay + duration;
        }
        state_ = State::pending;
        break;
    }
    case State::pending:
        if (host.now_millis(host.context) < trigger_millis_) {
            return;
        }
        if (sprint_mode) {
            sprint.pause_next_phase();
            if (host.sprint_key_down(host.context)) {
                host.set_binding(host.context, binding, false);
            }
            if (host.sprinting(host.context)) {
                host.set_horizontal_collision(host.context);
            }
            state_ = State::idle;
        } else {
            host.set_binding(host.context, binding, binding != Module39Binding::forward);
            state_ = State::active;
        }
        break;
    case State::active:
        if (sprint_mode || host.now_millis(host.context) < finish_millis_) {
            return;
        }
        if (binding != Module39Binding::forward || host.restore_forward(host.context)) {
            host.set_binding(host.context, binding, binding == Module39Binding::forward);
        }
        state_ = State::idle;
        break;
    }
}

}
