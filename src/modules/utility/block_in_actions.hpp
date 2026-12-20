#pragma once

#include "block_in_targets.hpp"
#include "../combat/aim_assist_relative_turn.hpp"

namespace opendrip {

enum class Module39Binding : uint8_t { use = 1, forward, left, back, right, jump, sneak, sprint = 8, drop = 9, inventory };

struct Module39ActionHost {
    void* context = nullptr;
    std::optional<Module39Cell> (*aim_ray)(void*, Module39Angles, double, float) = nullptr;
    void (*turn)(void*, float mouse_x, float mouse_y) = nullptr;
    bool (*binding_down)(void*, Module39Binding) = nullptr;
    void (*set_binding)(void*, Module39Binding, bool) = nullptr;
    void (*restore_binding)(void*, Module39Binding) = nullptr;
    void (*override_binding)(void*, Module39Binding, bool) = nullptr;
    void (*schedule_use_release)(void*, uint32_t delay_millis) = nullptr;
};

struct Module39ActionFrame {
    TrajectoryPosition previous_position{};
    TrajectoryPosition position{};
    Module39Angles angles{};
    float eye_height = 0.0f;
    float partial_tick = 0.0f;
    double elapsed = 0.0;
    bool modern = false;
};

enum class Module39ViewStep { settled, turning, discard_target, unavailable };

class Module39Actions {
public:
    explicit Module39Actions(uint32_t rotation_seed = 0) noexcept;

    void begin() noexcept;
    void reset(const Module39ActionHost& host) noexcept;
    void sample_sensitivity(float sensitivity) noexcept;
    void sample_speed(float speed) noexcept;
    void stage_one_movement(bool active_at_entry, bool suppress_movement, const Module39ActionHost& host) noexcept;
    bool center(const TrajectoryPosition& player, Module39Cell cell, float yaw, const Module39ActionHost& host) noexcept;
    void press_use(const Module39ActionHost& host) const noexcept;

    Module39ViewStep update_view(const Module39ActionFrame& frame, const Module39Target& target,
                                 bool post_use_pending, const Module39ActionHost& host) noexcept;
    Module39ViewStep restore_view(const Module39ActionFrame& frame, Module39Angles saved,
                                  const Module39ActionHost& host) noexcept;

private:
    void restore_movement(const Module39ActionHost& host) noexcept;
    static void set_movement_override(bool suppress, const Module39ActionHost& host) noexcept;
    static void set_movement(Module39Binding binding, bool pressed, const Module39ActionHost& host) noexcept;
    Module39ViewStep turn_toward(const Module39ActionFrame& frame, Module39Angles target,
                                 const Module39ActionHost& host) noexcept;

    double pending_yaw_ = 0.0;
    double pending_pitch_ = 0.0;
    float sensitivity_factor_ = 0.0f;
    TurnInterpolation speed_;
    bool movement_active_ = false;
    bool movement_restored_ = false;
};

}
