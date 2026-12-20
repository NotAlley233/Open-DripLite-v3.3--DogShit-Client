#include "block_in_actions.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {
namespace {

using Binding = Module39Binding;
constexpr std::array movement_bindings{Binding::forward, Binding::back, Binding::left, Binding::right, Binding::jump};

float wrap_yaw(float yaw) noexcept {
    const float remainder = std::fmod(yaw, 360.0f);
    const float positive_bound = remainder >= 180.0f ? remainder - 360.0f : remainder;
    return positive_bound < -180.0f ? positive_bound + 360.0f : positive_bound;
}

Module39Angles target_angles(const Module39ActionFrame& frame, const Module39Target& target) noexcept {
    TrajectoryPosition delta{};
    for (std::size_t axis = 0; axis < delta.size(); ++axis) {
        double eye = frame.previous_position[axis] +
                     (frame.position[axis] - frame.previous_position[axis]) * frame.partial_tick;
        if (axis == 1) {
            eye += frame.eye_height;
        }
        delta[axis] = (target.cell[axis] + target.local_hit[axis]) - eye;
    }
    constexpr double pi = 3.141592653589793;
    const double horizontal = std::sqrt(delta[0] * delta[0] + delta[2] * delta[2]);
    return {static_cast<float>(std::atan2(delta[2], delta[0]) * 180.0 / pi) - 90.0f,
            static_cast<float>(std::atan2(delta[1], horizontal) * -180.0 / pi)};
}

}

Module39Actions::Module39Actions(uint32_t rotation_seed) noexcept : speed_(4.0f, 5.0f, rotation_seed) {}

void Module39Actions::begin() noexcept {
    pending_yaw_ = 0.0;
    pending_pitch_ = 0.0;
    movement_restored_ = false;
}

void Module39Actions::reset(const Module39ActionHost& host) noexcept {
    pending_yaw_ = 0.0;
    pending_pitch_ = 0.0;
    stage_one_movement(false, true, host);
    restore_movement(host);
}

void Module39Actions::sample_sensitivity(float sensitivity) noexcept {
    sensitivity_factor_ = mouse_sensitivity_step(sensitivity);
}

void Module39Actions::sample_speed(float speed) noexcept {
    speed_.range(speed * 0.9f, speed * 1.1f);
}

Module39ViewStep Module39Actions::turn_toward(const Module39ActionFrame& frame, Module39Angles target,
                                              const Module39ActionHost& host) noexcept {
    if (!host.turn) {
        return Module39ViewStep::unavailable;
    }
    const float yaw = static_cast<float>(frame.angles.yaw + pending_yaw_);
    const float pitch = static_cast<float>(frame.angles.pitch + pending_pitch_);
    const float yaw_error = wrap_yaw(static_cast<float>(static_cast<double>(target.yaw) - yaw));
    const float pitch_error = frame.modern
        ? static_cast<float>(static_cast<double>(target.pitch) - pitch)
        : static_cast<float>(static_cast<double>(pitch) - target.pitch);
    if (yaw_error != 0.0f || pitch_error != 0.0f) {
        const float speed = speed_.advance(frame.elapsed);
        const float distance = std::sqrt(pitch_error * pitch_error + yaw_error * yaw_error);
        const float scale = std::sqrt(std::fmin(distance * 0.5f, 1.0f)) * 0.8f + 0.2f;
        const float step = scale * speed;
        const float elapsed = static_cast<float>(frame.elapsed);
        pending_yaw_ += (step * yaw_error) * elapsed;
        pending_pitch_ += (step * pitch_error) * elapsed;
    }
    const float mouse_x = quantize_mouse_turn(pending_yaw_, sensitivity_factor_);
    const float mouse_y = quantize_mouse_turn(pending_pitch_, sensitivity_factor_);
    if (mouse_x == 0.0f && mouse_y == 0.0f) {
        return Module39ViewStep::settled;
    }
    host.turn(host.context, mouse_x, mouse_y);
    return std::abs(yaw_error) > 1.5f || std::abs(pitch_error) > 1.5f
        ? Module39ViewStep::turning : Module39ViewStep::settled;
}

Module39ViewStep Module39Actions::update_view(const Module39ActionFrame& frame, const Module39Target& target,
                                              bool post_use_pending, const Module39ActionHost& host) noexcept {
    const auto angles = target_angles(frame, target);
    if (!post_use_pending) {
        if (!host.aim_ray) {
            return Module39ViewStep::unavailable;
        }
        if (host.aim_ray(host.context, angles, 4.5, frame.partial_tick) != target.cell) {
            return Module39ViewStep::discard_target;
        }
    }
    const auto result = turn_toward(frame, angles, host);
    return result == Module39ViewStep::settled ? Module39ViewStep::turning : result;
}

Module39ViewStep Module39Actions::restore_view(const Module39ActionFrame& frame, Module39Angles saved,
                                               const Module39ActionHost& host) noexcept {
    return turn_toward(frame, saved, host);
}

void Module39Actions::set_movement_override(bool suppress, const Module39ActionHost& host) noexcept {
    if (host.override_binding) {
        for (const auto binding : movement_bindings) {
            host.override_binding(host.context, binding, suppress);
        }
    }
}

void Module39Actions::stage_one_movement(bool active_at_entry, bool suppress_movement,
                                        const Module39ActionHost& host) noexcept {
    if (movement_active_ != active_at_entry) {
        movement_active_ = active_at_entry;
        if (suppress_movement) {
            set_movement_override(active_at_entry, host);
        }
    }
}

void Module39Actions::restore_movement(const Module39ActionHost& host) noexcept {
    if (movement_restored_) {
        return;
    }
    movement_restored_ = true;
    if (host.restore_binding) {
        for (const auto binding : movement_bindings) {
            host.restore_binding(host.context, binding);
        }
    }
}

void Module39Actions::set_movement(Module39Binding binding, bool pressed, const Module39ActionHost& host) noexcept {
    if (host.binding_down && host.set_binding && host.binding_down(host.context, binding) != pressed) {
        host.set_binding(host.context, binding, pressed);
    }
}

bool Module39Actions::center(const TrajectoryPosition& player, Module39Cell cell, float yaw,
                              const Module39ActionHost& host) noexcept {
    const double x = player[0] - (cell[0] + 0.5);
    const double z = player[2] - (cell[2] + 0.5);
    if (x >= -0.2 && x <= 0.2 && z >= -0.2 && z <= 0.2) {
        restore_movement(host);
        return true;
    }

    set_movement(Binding::jump, false, host);
    movement_restored_ = false;
    const float radians = yaw * 0.01745329238474369f;
    const float sine = static_cast<float>(std::sin(static_cast<double>(radians)));
    const float cosine = static_cast<float>(std::cos(static_cast<double>(radians)));
    const float lateral = static_cast<float>(z * sine + x * cosine);
    const float longitudinal = static_cast<float>(z * cosine - x * sine);
    const float distance = std::sqrt(lateral * lateral + longitudinal * longitudinal);
    const float denominator = distance > 0.001f ? distance : 1.0f;
    const float along = longitudinal / denominator;
    const float across = lateral / denominator;

    if ((longitudinal > 0.2 || longitudinal < -0.2) && along > 0.1f) {
        set_movement(Binding::back, true, host);
    } else if ((longitudinal > 0.2 || longitudinal < -0.2) && along < -0.1f) {
        set_movement(Binding::back, false, host);
        set_movement(Binding::forward, true, host);
    } else {
        set_movement(Binding::forward, false, host);
        set_movement(Binding::back, false, host);
    }

    if ((lateral > 0.2 || lateral < -0.2) && across > 0.1f) {
        set_movement(Binding::right, true, host);
    } else if ((lateral > 0.2 || lateral < -0.2) && across < -0.1f) {
        set_movement(Binding::right, false, host);
        set_movement(Binding::left, true, host);
    } else {
        set_movement(Binding::right, false, host);
        set_movement(Binding::left, false, host);
    }
    return false;
}

void Module39Actions::press_use(const Module39ActionHost& host) const noexcept {
    if (host.set_binding && host.schedule_use_release) {
        host.set_binding(host.context, Binding::use, true);
        host.schedule_use_release(host.context, 50);
    }
}

}
