#include "auto_clicker_phase_one.hpp"

#include <limits>

namespace opendrip {

void Module7PhaseOne::update(const Module7PhaseOneFrame& frame) noexcept {
    const bool has_context = frame.has_local_player && frame.has_world && frame.has_settings;
    const bool has_nearest = has_context && frame.nearest_hurt_time.has_value();
    const auto elapsed = static_cast<uint32_t>(frame.local_age) - static_cast<uint32_t>(frame.last_attack_age);
    const bool attack_older_than_40 = elapsed > 40u && elapsed <= std::numeric_limits<int32_t>::max();
    state_.hurt_cycle = update_hurt_cycle(frame, has_nearest, frame.interactable && has_context, attack_older_than_40);
    state_.attack_delay_gate = frame.interactable && (!has_nearest || attack_older_than_40 ||
                                                       *frame.nearest_hurt_time < 3 || frame.local_hurt_time > 0);
}

void Module7PhaseOne::clear_hurt_cycle_flags() noexcept {
    state_.fall_latched = false;
    clear_waiting_for_fall();
}

Module7HurtCycle Module7PhaseOne::update_hurt_cycle(const Module7PhaseOneFrame& frame, bool has_nearest,
                                                  bool available, bool attack_older_than_40) noexcept {
    if (!available) {
        state_.latched_attack_age = -1;
        clear_hurt_cycle_flags();
        return Module7HurtCycle::reset;
    }
    if (state_.fall_latched) {
        if (has_nearest) {
            if (state_.latched_attack_age == -1) {
                state_.latched_attack_age = frame.last_attack_age;
            } else if (state_.latched_attack_age != frame.last_attack_age && attack_older_than_40) {
                clear_hurt_cycle_flags();
                return Module7HurtCycle::reset;
            }
        }
        return Module7HurtCycle::fall_latched;
    }
    if (state_.waiting_for_fall) {
        if (frame.vertical_velocity <= 0.0f) {
            state_.waiting_for_fall = false;
            state_.fall_latched = true;
            state_.latched_attack_age = -1;
            return Module7HurtCycle::fall_latched;
        }
        return Module7HurtCycle::waiting_for_fall;
    }
    state_.waiting_for_fall = frame.local_hurt_time > 0;
    return state_.waiting_for_fall ? Module7HurtCycle::waiting_for_fall : Module7HurtCycle::ready;
}

}
