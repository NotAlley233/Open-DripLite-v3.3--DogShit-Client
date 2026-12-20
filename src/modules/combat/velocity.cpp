#include "velocity.hpp"

#include <cmath>
#include <limits>

namespace opendrip {
namespace {

std::array<double, 3> displacement(const Module38Frame& frame, const Module38Candidate& candidate) noexcept {
    return {candidate.position[0] - frame.position[0], candidate.position[1] - frame.position[1],
            candidate.position[2] - frame.position[2]};
}

double length_squared(const std::array<double, 3>& delta) noexcept {
    return (delta[0] * delta[0] + delta[1] * delta[1]) + delta[2] * delta[2];
}

float bearing(const std::array<double, 3>& delta, double pi) noexcept {
    return static_cast<float>(std::atan2(delta[2], delta[0]) * 180.0 / pi - 90.0);
}

float wrap_yaw(float yaw) noexcept {
    yaw = std::fmod(yaw, 360.0f);
    if (yaw >= 180.0f) {
        yaw -= 360.0f;
    } else if (yaw < -180.0f) {
        yaw += 360.0f;
    }
    return yaw;
}

bool has_player_at_angle(const Module38Frame& frame, bool away) noexcept {
    constexpr double pi = 3.14159265359;
    for (const auto& candidate : frame.players) {
        if (candidate.local_player) {
            continue;
        }
        const auto delta = displacement(frame, candidate);
        if (length_squared(delta) > 36.0) {
            continue;
        }
        const float angle = std::abs(wrap_yaw(bearing(delta, pi) - frame.yaw));
        if (away ? angle > 60.0f : angle < 50.0f) {
            return true;
        }
    }
    return false;
}

const Module38Candidate* nearest_target(const Module38Frame& frame) noexcept {
    constexpr double pi = 3.141592653589793;
    double best_distance = std::numeric_limits<float>::max();
    const Module38Candidate* nearest = nullptr;
    for (const auto& candidate : frame.players) {
        if (candidate.local_player || candidate.dead || candidate.health <= 0.0f) {
            continue;
        }
        const auto delta = displacement(frame, candidate);
        const float angle = wrap_yaw(frame.yaw - bearing(delta, pi));
        if (angle > 45.0f) {
            continue;
        }
        const double distance = length_squared(delta);
        if (distance <= 64.0 && distance < best_distance) {
            nearest = &candidate;
            best_distance = distance;
        }
    }
    return nearest;
}

int32_t increment(int32_t value) noexcept {
    return static_cast<int32_t>(static_cast<uint32_t>(value) + 1u);
}

int32_t subtract(int32_t first, int32_t second) noexcept {
    return static_cast<int32_t>(static_cast<uint32_t>(first) - static_cast<uint32_t>(second));
}

void set_jump(const Module38Frame& frame, const Module38Host& host, bool pressed) {
    if (frame.input_available && frame.settings_available && host.set_jump) {
        host.set_jump(host.context, pressed);
    }
}

}

Module38::Module38(uint32_t seed) noexcept : random_(seed) {}

double Module38::random_unit() noexcept {
    const double low = static_cast<double>(random_());
    const double high = static_cast<double>(random_());
    return (high * 0x1p32 + low) * 0x1p-64;
}

void Module38::release_jump(const Module38Frame& frame, const Module38Host& host) {
    if (state_.jump_pending) {
        set_jump(frame, host, false);
        state_.jump_pending = false;
    }
}

bool Module38::target_hurt_allows(const Module38Frame& frame) noexcept {
    if (frame.hurt_time >= 9) {
        state_.target_hurt_increases = 0;
        return true;
    }
    const auto* target = nearest_target(frame);
    if (!target) {
        state_.target_hurt_increases = 0;
        state_.target_hurt_time = 0;
        state_.target_id = -1;
        return true;
    }
    if (state_.target_id == -1 || target->id != state_.target_id) {
        state_.target_id = target->id;
        state_.target_hurt_increases = 0;
        return true;
    }
    if (subtract(frame.age, frame.last_attack_age) >= 16) {
        state_.target_hurt_increases = 0;
        return true;
    }
    if (target->hurt_time > state_.target_hurt_time) {
        state_.target_hurt_increases = increment(state_.target_hurt_increases);
    }
    state_.target_hurt_time = target->hurt_time;
    return state_.target_hurt_increases == 0;
}

void Module38::phase_one(Module38Options& options, const Module38Frame& frame, const Module38Host& host) {
    release_jump(frame, host);
    if (!frame.player_available || !frame.world_available || !frame.settings_available) {
        return;
    }

    const bool attack = frame.left_down || (frame.last_secondary_attack_millis &&
        frame.millis - *frame.last_secondary_attack_millis <= 200);
    state_.attack_gap = attack ? 0 : increment(state_.attack_gap);
    if ((options.require_attack && state_.attack_gap > 0) ||
        (options.require_sprinting && !frame.sprinting) ||
        (options.check_target_hurt && !target_hurt_allows(frame))) {
        return;
    }

    if (options.mode == 0) {
        const int32_t expected_hurt = options.hurt_offset == 0 && frame.version >= 17 ? 9 :
            subtract(10, options.hurt_offset);
        if (frame.hurt_time != expected_hurt) {
            state_.hurt_latched = false;
            return;
        }
        if (state_.hurt_latched) {
            return;
        }
        state_.hurt_latched = true;
    }

    if (random_unit() * 100.0 > static_cast<double>(options.chance)) {
        return;
    }
    const bool nearby = options.require_nearby && has_player_at_angle(frame, false);
    if (options.mode == 1) {
        if (static_cast<float>(frame.velocity[1]) > 0.0f && frame.on_ground && frame.sprinting) {
            set_jump(frame, host, true);
            state_.jump_pending = true;
        }
        return;
    }
    if (options.mode != 0) {
        return;
    }

    float minimum = options.horizontal_min;
    float maximum = options.horizontal_max;
    if (!nearby) {
        if (options.away_min < 100.0f) {
            options.away_min = 100.0f;
        }
        if (options.away_max < 100.0f) {
            options.away_max = 100.0f;
        }
        const bool use_away_range = (options.away_min != 100.0f || options.away_max != 100.0f) &&
            has_player_at_angle(frame, true);
        if (use_away_range) {
            minimum = options.away_min;
            maximum = options.away_max;
        } else if (options.require_nearby) {
            return;
        }
    }

    const double width = static_cast<double>(maximum - minimum);
    float scale = static_cast<float>(width * random_unit() + static_cast<double>(minimum));
    scale = scale > minimum ? scale : minimum;
    scale = scale < maximum ? scale : maximum;
    const double factor = static_cast<double>(scale / 100.0f);
    const double x = static_cast<double>(static_cast<float>(frame.velocity[0])) * factor;
    const double z = static_cast<double>(static_cast<float>(frame.velocity[2])) * factor;
    if (host.set_horizontal_velocity) {
        host.set_horizontal_velocity(host.context, x, z);
    }
}

}
