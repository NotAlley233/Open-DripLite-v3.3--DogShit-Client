#include "hit_select.hpp"

namespace opendrip {
namespace {

constexpr bool count_at_least(uint32_t count, uint32_t minimum) noexcept {
    return count < 0x80000000u && count >= minimum;
}

}

bool Module44::key(int32_t virtual_key, bool pressed) noexcept {
    if (virtual_key != 1) {
        return false;
    }
    if (!state_.blocked) {
        state_.saw_unblocked_event = true;
        return false;
    }
    if (pressed) {
        state_.swing_requested = true;
        return true;
    }
    if (state_.release_consumed) {
        return false;
    }
    state_.release_consumed = true;
    return true;
}

void Module44::deactivate() noexcept {
    state_.blocked = false;
    state_.release_consumed = false;
    state_.zero_hurt_match = false;
}

void Module44::clear_zero_hurt_window() noexcept {
    state_.zero_hurt_frames = 0;
    state_.zero_hurt_match = false;
}

void Module44::clear_phase_input() noexcept {
    deactivate();
    clear_zero_hurt_window();
    state_.saw_unblocked_event = false;
    state_.event_frames = 0;
    state_.swing_requested = false;
}

void Module44::track_hits(const Module44Frame& frame) noexcept {
    if (!frame.nearest) {
        state_.tracked_id = -1;
        state_.tracked_hurt = 0;
        state_.hit_count = 0;
        return;
    }
    if (frame.local_hurt_time >= 9) {
        state_.hit_count = 0;
        return;
    }
    const auto& target = *frame.nearest;
    if (state_.tracked_id == -1 || state_.tracked_id != target.id) {
        state_.tracked_id = target.id;
        state_.hit_count = 0;
        return;
    }
    const auto elapsed = static_cast<uint32_t>(frame.local_age) - static_cast<uint32_t>(frame.last_attack_age);
    if (count_at_least(elapsed, 16)) {
        state_.hit_count = 0;
        return;
    }
    if (target.hurt_time > state_.tracked_hurt) {
        ++state_.hit_count;
    }
    state_.tracked_hurt = target.hurt_time;
}

void Module44::phase_one(const Module44Options& options, const Module44Frame& frame, const Module44Host& host) {
    if (!frame.interactable) {
        clear_phase_input();
        state_.tracked_id = -1;
        state_.tracked_hurt = 0;
        state_.hit_count = 0;
        return;
    }
    track_hits(frame);
    if (!frame.nearest || !count_at_least(state_.hit_count, 2)) {
        clear_phase_input();
        return;
    }

    const auto crosshair = host.crosshair ? host.crosshair(host.context) : Module44Crosshair{};
    const int32_t hurt_time = crosshair.hurt_override.value_or(frame.nearest->hurt_time);
    if (state_.saw_unblocked_event) {
        ++state_.event_frames;
        state_.saw_unblocked_event = false;
    }

    const bool above_threshold = hurt_time > options.hurt_threshold;
    if (!above_threshold && !count_at_least(state_.event_frames, 4)) {
        state_.blocked = false;
        state_.release_consumed = false;
        if (crosshair.matches_nearest && !state_.local_hurt_latched && hurt_time <= 0) {
            state_.zero_hurt_match = !count_at_least(state_.zero_hurt_frames++, 5);
        } else {
            clear_zero_hurt_window();
        }
    } else {
        if (!above_threshold) {
            state_.event_frames = 0;
        }
        state_.local_hurt_latched = frame.local_hurt_time > 0;
        state_.blocked = !state_.local_hurt_latched;
        if (state_.blocked) {
            state_.event_frames = 0;
        } else {
            state_.release_consumed = false;
        }
        clear_zero_hurt_window();
    }
    if (state_.swing_requested) {
        if (options.animate_swing && host.swing) {
            host.swing(host.context);
        }
        state_.swing_requested = false;
    }
}

}
