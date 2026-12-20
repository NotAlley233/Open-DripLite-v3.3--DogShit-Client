#pragma once

#include "triggerbot_selection.hpp"

#include <random>

namespace opendrip {

struct SecondaryAssociationPolicy {
    SecondaryAssociationSelectionOptions selection;
    float minimum_cooldown_percent = 0.0f;
    bool use_fixed_legacy_cooldown = false;
    bool require_held_weapon = false;
    bool allow_axe = false;
    bool require_manual_attack_idle = false;
    bool require_falling = false;
    bool wait_for_descent = false;
    bool blocking_axe_active = false;
};

struct SecondaryAssociationReadiness {
    double y = 0.0;
    float velocity_y = 0.0f;
    float cooldown = 0.0f;
    bool interaction = false;
    bool grounded = false;
    bool passenger = false;
    bool held_weapon = false;
    bool manual_attack = false;
    bool entity_crosshair = false;
};

class SecondaryAssociation {
public:
    void seed(uint32_t value) noexcept { engine_.seed(value); }
    bool accept_tick(std::optional<int32_t> tick) noexcept;
    bool ready(const SecondaryAssociationPolicy& policy, const SecondaryAssociationReadiness& inputs) noexcept;
    bool publish(const SecondaryAssociationPolicy& policy, const SecondaryAssociationSelection& selection,
                 int32_t higher_priority_id, int32_t lower_priority_id) noexcept;
    uint64_t finish_publication() noexcept;
    void clear_frame() noexcept;
    void disable() noexcept { published_id_ = -1; }
    int32_t published_id() const noexcept { return published_id_; }
    bool has_ground_or_mount() const noexcept { return ground_or_mount_ticks_ != 0; }

private:
    double random_unit() noexcept;

    int32_t last_tick_ = 0;
    int32_t published_id_ = -1;
    uint32_t ready_ticks_ = 0;
    uint32_t ground_or_mount_ticks_ = 0;
    uint32_t manual_idle_ticks_ = 0;
    double last_y_ = 0.0;
    float last_cooldown_ = 0.0f;
    float cooldown_threshold_ = 0.0f;
    float extended_cooldown_ = 1.0f;
    bool range_chance_rolled_ = false;
    bool extended_timing_ = false;
    std::mt19937 engine_;
};

}
