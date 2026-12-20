#include "lag_range.hpp"

#include <algorithm>
#include <cstring>
#include <type_traits>

namespace opendrip {
namespace {

template<class Int>
Int subtract_wrapped(Int left, Int right) noexcept {
    using Unsigned = std::make_unsigned_t<Int>;
    const Unsigned difference = static_cast<Unsigned>(left) - static_cast<Unsigned>(right);
    Int result;
    std::memcpy(&result, &difference, sizeof result);
    return result;
}

double distance_squared(const std::array<double, 3>& point, const std::array<double, 3>& player) noexcept {
    const double dx = point[0] - player[0];
    const double dy = point[1] - player[1];
    const double dz = point[2] - player[2];
    return (dy * dy + dx * dx) + dz * dz;
}

}

void WriteDelayState::clear_selection() noexcept {
    state_.mode = WriteDelayMode::idle;
    state_.started_millis = 0;
    state_.target_entity_id = 0;
}

void WriteDelayState::reset() noexcept {
    clear_selection();
    state_.stage_countdown = 0;
    state_.attack_latched = false;
    state_.weapon_latched = false;
    state_.primary_color = 0;
    state_.secondary_color = 0;
}

void WriteDelayState::sample_distances(const std::function<double()>& draw_random) {
    // A NaN sample selects the lower endpoint, matching the original SSE clamp.
    const double near_sample = draw_random();
    state_.near_distance = std::min(std::max(8.0f, static_cast<float>(near_sample + near_sample + 8.0)), 10.0f);
    const double far_sample = draw_random();
    state_.far_distance = std::min(std::max(12.0f, static_cast<float>(far_sample * 8.0 + 12.0)), 20.0f);
}

void WriteDelayState::release(const std::function<double()>& draw_random) {
    clear_selection();
    state_.release_countdown = 5;
    sample_distances(draw_random);
    state_.primary_color = 0;
    state_.secondary_color = 0;
}

void WriteDelayState::stage2(const WriteDelayFrame& frame, bool require_weapon,
                             const std::function<double()>& draw_random) {
    if (!frame.ready) {
        reset();
        return;
    }
    const auto previous_countdown = state_.stage_countdown;
    state_.stage_countdown = subtract_wrapped(previous_countdown, std::int32_t{1});
    if (previous_countdown > 1) {
        return;
    }

    if (require_weapon && !frame.holds_weapon) {
        if (state_.weapon_latched) {
            reset();
        }
        state_.release_countdown = 5;
        return;
    }
    if (!state_.weapon_latched) {
        sample_distances(draw_random);
        state_.started_millis = 0;
        state_.stage_countdown = 0;
        state_.weapon_latched = true;
    }

    const bool active = state_.mode != WriteDelayMode::idle;
    state_.primary_color = active ? 0xffdd2222u : 0;
    state_.secondary_color = active ? 0xffdd9999u : 0;
    const auto target_hurt = frame.attack_target_hurt_time;
    if (subtract_wrapped(frame.player_age, frame.last_attack_age) <= 1) {
        if (!target_hurt || *target_hurt > 2) {
            state_.attack_latched = false;
        } else if (*target_hurt > 0 || !state_.attack_latched) {
            state_.attack_latched = *target_hurt <= 0;
            state_.previous_target_hurt_time = *target_hurt;
            release(draw_random);
            return;
        }
    } else if (!target_hurt || *target_hurt > state_.previous_target_hurt_time) {
        state_.attack_latched = false;
    }

    if (active && frame.player_hurt_time > 8) {
        release(draw_random);
        return;
    }
    if (state_.release_countdown > 0) {
        return;
    }

    const float near_squared = state_.near_distance * state_.near_distance;
    if (state_.mode == WriteDelayMode::idle) {
        const float far_squared = state_.far_distance * state_.far_distance;
        for (const auto& candidate : frame.candidates) {
            if (!candidate.eligible) {
                continue;
            }
            const double squared = distance_squared(candidate.position, frame.player_position);
            if (squared <= far_squared) {
                state_.mode = squared <= near_squared ? WriteDelayMode::full : WriteDelayMode::ramp;
                state_.target_entity_id = candidate.entity_id;
                state_.started_millis = frame.timestamp_millis;
                return;
            }
        }
    } else if (state_.mode == WriteDelayMode::ramp && state_.target_entity_id != 0 &&
               subtract_wrapped(frame.timestamp_millis, state_.started_millis) < 1000) {
        for (const auto& candidate : frame.candidates) {
            if (candidate.entity_id == state_.target_entity_id &&
                distance_squared(candidate.position, frame.player_position) <= near_squared) {
                state_.mode = WriteDelayMode::full;
                return;
            }
        }
    }
}

NativeWriteMode WriteDelayState::query_delay(bool allowed, std::int32_t configured_delay, std::int32_t& milliseconds,
                                            const std::function<std::int64_t()>& unix_microseconds) {
    if (!allowed) {
        return NativeWriteMode::pass;
    }
    if (state_.release_countdown > 0) {
        --state_.release_countdown;
        return NativeWriteMode::pass;
    }

    if (state_.mode == WriteDelayMode::full) {
        milliseconds = configured_delay;
    } else if (state_.mode == WriteDelayMode::ramp) {
        const auto elapsed = subtract_wrapped(unix_microseconds() / 1000, state_.started_millis);
        const double fraction = static_cast<double>(std::clamp<std::int64_t>(elapsed, 0, 1000)) / 1000.0;
        const auto scaled = static_cast<std::int32_t>(configured_delay * fraction);
        if (scaled > 0) {
            milliseconds = scaled;
        }
    }
    return NativeWriteMode::timed;
}

}
