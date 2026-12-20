#include "triggerbot.hpp"

#include <algorithm>

namespace opendrip {

bool SecondaryAssociation::accept_tick(std::optional<int32_t> tick) noexcept {
    if (!tick) {
        last_tick_ = 0;
        return false;
    }
    if (*tick == last_tick_) {
        return false;
    }
    last_tick_ = *tick;
    return true;
}

bool SecondaryAssociation::ready(const SecondaryAssociationPolicy& policy,
                                 const SecondaryAssociationReadiness& inputs) noexcept {
    const auto delta_y = inputs.y - last_y_;
    last_y_ = inputs.y;
    ground_or_mount_ticks_ = inputs.grounded || inputs.passenger ? ground_or_mount_ticks_ + 1u : 0;
    const auto prior_ticks = ready_ticks_++;
    if (prior_ticks == 0 || prior_ticks >= 0x80000000u) {
        return false;
    }
    if (!inputs.interaction || (policy.require_held_weapon && !inputs.held_weapon) ||
        (policy.require_falling && (inputs.velocity_y >= 0.0f || inputs.grounded))) {
        published_id_ = -1;
        return false;
    }
    if (policy.require_manual_attack_idle) {
        if (inputs.manual_attack) {
            manual_idle_ticks_ = 0;
            published_id_ = -1;
            return false;
        }
        if (manual_idle_ticks_++ < 4) {
            published_id_ = -1;
            return false;
        }
    }
    if (policy.selection.modern && policy.selection.range_extension == 0 && !inputs.entity_crosshair) {
        published_id_ = -1;
        return false;
    }

    float minimum = cooldown_threshold_;
    if (policy.wait_for_descent && !has_ground_or_mount()) {
        if (delta_y >= 0.0) {
            return false;
        }
        minimum = std::min(minimum, 0.8f);
    }
    if (policy.blocking_axe_active) {
        minimum = 0.0f;
    }
    if (policy.selection.range_extension > 0 && extended_timing_) {
        minimum *= extended_cooldown_;
    }
    if (inputs.cooldown > last_cooldown_) {
        range_chance_rolled_ = false;
    }
    last_cooldown_ = inputs.cooldown;
    return !(minimum > inputs.cooldown);
}

double SecondaryAssociation::random_unit() noexcept {
    const double low = static_cast<double>(engine_());
    const double high = static_cast<double>(engine_());
    return (high * 4294967296.0 + low) * 0x1p-64;
}

bool SecondaryAssociation::publish(const SecondaryAssociationPolicy& policy, const SecondaryAssociationSelection& selection,
                                    int32_t higher_priority_id, int32_t lower_priority_id) noexcept {
    const auto id = selection.candidate_id.value_or(-1);
    published_id_ = id;
    if (!selection.candidate_id || (higher_priority_id != -1 && higher_priority_id != id) ||
        (id == -1 && lower_priority_id != -1)) {
        published_id_ = -1;
        return false;
    } else if (!selection.exceeds_base_range) {
        range_chance_rolled_ = extended_timing_ = false;
    } else if (!range_chance_rolled_) {
        range_chance_rolled_ = true;
        const auto roll = std::clamp(static_cast<int>(random_unit() * 99.0 + 1.0), 1, 100);
        if (roll > policy.selection.range_extension) {
            published_id_ = -1;
            return false;
        }
        extended_timing_ = true;
        extended_cooldown_ = std::clamp(static_cast<float>(random_unit() * 0.29999998211860657 +
                                                           0.4000000059604645), 0.4f, 0.7f);
    }
    cooldown_threshold_ = policy.minimum_cooldown_percent / 100.0f;
    if (!policy.use_fixed_legacy_cooldown) {
        const auto multiplier = std::clamp(static_cast<float>(random_unit() * 0.1499999761581421 +
                                                              0.8500000238418579), 0.85f, 1.0f);
        cooldown_threshold_ *= multiplier;
    }
    return true;
}

uint64_t SecondaryAssociation::finish_publication() noexcept {
    const auto delay = std::clamp(static_cast<int>(90.0 * random_unit() + 10.0), 10, 100);
    ready_ticks_ = 0;
    return 50 + static_cast<uint64_t>(delay);
}

void SecondaryAssociation::clear_frame() noexcept {
    last_y_ = 0.0;
    published_id_ = -1;
}

}
