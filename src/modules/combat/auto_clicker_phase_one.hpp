#pragma once

#include <cstdint>
#include <optional>

namespace opendrip {

enum class Module7HurtCycle : uint32_t {
    reset = 0,
    ready = 1,
    waiting_for_fall = 2,
    fall_latched = 3,
};

struct Module7PhaseOneFrame {
    bool interactable = false;
    bool has_local_player = false;
    bool has_world = false;
    bool has_settings = false;
    int32_t local_hurt_time = 0;
    int32_t local_age = 0;
    int32_t last_attack_age = 0;
    float vertical_velocity = 0.0f;
    std::optional<int32_t> nearest_hurt_time;
};

struct Module7PhaseOneState {
    Module7HurtCycle hurt_cycle = Module7HurtCycle::reset;
    int32_t latched_attack_age = -1;
    bool fall_latched = false;
    bool waiting_for_fall = false;
    bool attack_delay_gate = false;
};

class Module7PhaseOne {
public:
    void update(const Module7PhaseOneFrame& frame) noexcept;
    void clear_hurt_cycle_flags() noexcept;
    void clear_waiting_for_fall() noexcept { state_.waiting_for_fall = false; }
    void deactivate() noexcept {}
    const Module7PhaseOneState& state() const noexcept { return state_; }

private:
    Module7HurtCycle update_hurt_cycle(const Module7PhaseOneFrame& frame, bool has_nearest,
                                      bool available, bool attack_older_than_40) noexcept;

    Module7PhaseOneState state_;
};

}
