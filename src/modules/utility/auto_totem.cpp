#include "auto_totem.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace opendrip {
namespace {

constexpr int32_t no_slot = -1;
constexpr int32_t no_delay = -1;

bool ready(const OffhandTotemFrame& frame) noexcept {
    return frame.has_player && frame.has_world && frame.has_settings;
}

float sampled_health(OffhandTotemHealth health, bool current) noexcept {
    if (health.cached) {
        return health.value;
    }
    if (std::isnan(health.value)) {
        return 20.0f;
    }
    return current && health.value < 0.0f ? 0.0f : health.value;
}

int32_t truncate_delay(double delay) noexcept {
    constexpr int32_t minimum = std::numeric_limits<int32_t>::min();
    constexpr double upper_bound = -static_cast<double>(minimum);
    return delay >= minimum && delay < upper_bound ? static_cast<int32_t>(delay) : minimum;
}

int32_t sample_delay(int32_t setting, const OffhandTotemQueries& queries) {
    if (setting <= 0) {
        return 0;
    }
    const int32_t low = setting - 50;
    const int32_t high = static_cast<int32_t>(static_cast<uint32_t>(setting) + 50u);
    const double unit = queries.random_unit ? queries.random_unit(queries.context) : 0.0;
    const int32_t sample = truncate_delay(unit * 100.0 + static_cast<double>(low));
    return std::min(std::max(sample, low), high);
}

} // namespace

void OffhandTotem::step(const OffhandTotemOptions& options, const OffhandTotemFrame& frame,
                        const OffhandTotemQueries& queries) {
    if (frame.version < 24) {
        return;
    }
    if (!ready(frame)) {
        restore_slot_ = no_slot;
        deactivate(frame, queries);
        return;
    }
    if (!frame.interactable && !frame.inventory_open) {
        deactivate(frame, queries);
        return;
    }

    const auto current = queries.current_health ? queries.current_health(queries.context) : std::nullopt;
    if (!current) {
        return;
    }
    const float health = sampled_health(*current, true);
    const float threshold = static_cast<float>(options.health_threshold);
    if (health > threshold) {
        if (!options.restore || restore_slot_ == no_slot) {
            deactivate(frame, queries);
            return;
        }
        const auto maximum = queries.maximum_health ? queries.maximum_health(queries.context) : std::nullopt;
        if (!maximum) {
            return;
        }
        const float maximum_health = sampled_health(*maximum, false);
        const float recovery = threshold + 2.0f;
        const float target = maximum_health < recovery ? maximum_health : recovery;
        if (health >= target && swap(options, frame, queries, restore_slot_)) {
            restore_slot_ = no_slot;
            deactivate(frame, queries);
        }
        return;
    }

    if (queries.fire_resistance && queries.fire_resistance(queries.context) &&
        queries.regeneration && queries.regeneration(queries.context)) {
        const int32_t previous = effect_ticks_;
        effect_ticks_ = static_cast<int32_t>(static_cast<uint32_t>(effect_ticks_) + 1u);
        if (previous <= 18) {
            deactivate(frame, queries);
            return;
        }
    }

    const auto offhand = queries.offhand ? queries.offhand(queries.context) : OffhandTotemStack::unavailable;
    if (offhand == OffhandTotemStack::totem ||
        !queries.inventory_has_totem || !queries.inventory_has_totem(queries.context)) {
        deactivate(frame, queries);
        return;
    }
    const int32_t slot = queries.menu_totem_slot ? queries.menu_totem_slot(queries.context) : no_slot;
    if (swap(options, frame, queries, slot) && restore_slot_ == no_slot &&
        offhand != OffhandTotemStack::unavailable && queries.offhand_empty &&
        !queries.offhand_empty(queries.context)) {
        restore_slot_ = slot;
    }
}

void OffhandTotem::deactivate(const OffhandTotemFrame& frame, const OffhandTotemQueries& queries) {
    if (opened_inventory_ && ready(frame) && frame.inventory_open && !closing_inventory_ && queries.close_inventory) {
        queries.close_inventory(queries.context);
    }
    opened_inventory_ = false;
    closing_inventory_ = false;
    swap_latched_ = false;
    timer_start_ms_ = 0;
    pending_delay_ms_ = no_delay;
}

bool OffhandTotem::swap(const OffhandTotemOptions& options, const OffhandTotemFrame& frame,
                        const OffhandTotemQueries& queries, int32_t slot) {
    if (!frame.inventory_open) {
        timer_start_ms_ = 0;
        pending_delay_ms_ = no_delay;
        closing_inventory_ = false;
        swap_latched_ = false;
        if (!opened_inventory_ && queries.open_inventory && queries.open_inventory(queries.context)) {
            opened_inventory_ = true;
        }
        return false;
    }
    if (swap_latched_) {
        return false;
    }
    if (pending_delay_ms_ == no_delay) {
        pending_delay_ms_ = sample_delay(options.delay_ms, queries);
    }
    if (timer_start_ms_ == 0) {
        timer_start_ms_ = frame.now_ms;
    }
    if (timer_start_ms_ + static_cast<uint64_t>(pending_delay_ms_) > frame.now_ms ||
        !queries.swap_offhand || !queries.swap_offhand(queries.context, slot)) {
        return false;
    }
    if (opened_inventory_) {
        if (!closing_inventory_ && queries.close_inventory) {
            closing_inventory_ = queries.close_inventory(queries.context);
        }
        if (closing_inventory_) {
            opened_inventory_ = false;
        }
    }
    timer_start_ms_ = 0;
    pending_delay_ms_ = no_delay;
    swap_latched_ = true;
    return true;
}

} // namespace opendrip
