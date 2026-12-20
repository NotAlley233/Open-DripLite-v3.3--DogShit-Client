#include "auto_soup.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace opendrip {
namespace {

constexpr int32_t no_slot = -1;
constexpr int64_t tick_millis = 50;

bool is_hotbar_slot(int32_t slot) noexcept {
    return slot >= 0 && slot < 9;
}

float sampled_health(MushroomStewHealth health, bool current) noexcept {
    if (health.cached) {
        return health.value;
    }
    if (std::isnan(health.value)) {
        return 20.0f;
    }
    return current && health.value < 0.0f ? 0.0f : health.value;
}

int32_t truncate32(double value) noexcept {
    constexpr int32_t minimum = std::numeric_limits<int32_t>::min();
    constexpr double upper_bound = -static_cast<double>(minimum);
    return value >= minimum && value < upper_bound ? static_cast<int32_t>(value) : minimum;
}

int64_t start_delay(int32_t setting, const MushroomStewQueries& queries) {
    if (setting == 0) {
        return 0;
    }
    const int32_t low = setting > 0 ? setting - 1 : 1;
    const int32_t high = static_cast<int32_t>(static_cast<uint32_t>(setting) + 2u);
    const int32_t width = static_cast<int32_t>(static_cast<uint32_t>(high) - static_cast<uint32_t>(low));
    const double sample = queries.random_unit(queries.context);
    const int32_t ticks = truncate32(static_cast<double>(width) * sample + static_cast<double>(low));
    return static_cast<int64_t>(std::min(std::max(ticks, low), high)) * tick_millis;
}

int64_t event_delay(const MushroomStewQueries& queries) {
    const double millis = queries.random_unit(queries.context) * 50.0 + 25.0;
    // The native unsigned conversion makes an integral negative duration exceed 75.
    if (!(millis > -1.0 && millis < 75.0)) {
        return 75;
    }
    return std::max<int64_t>(25, static_cast<int64_t>(millis));
}

} // namespace

bool MushroomStew::key(const MushroomStewOptions& options, int32_t key, bool was_down, bool pressed) noexcept {
    if (options.mode != 1 || key != options.virtual_key) {
        return false;
    }
    armed_ = pressed && !was_down;
    return true;
}

std::optional<MushroomStewPlan> MushroomStew::step(const MushroomStewOptions& options,
                                                    const MushroomStewQueries& queries,
                                                    bool is_interactable, bool has_inventory) {
    if (!is_interactable) {
        reset();
        return std::nullopt;
    }
    if (!has_inventory) {
        return std::nullopt;
    }

    const float threshold = static_cast<float>(options.health_threshold);
    std::optional<int32_t> selected;
    if (options.mode == 0) {
        selected = queries.selected_slot(queries.context);
        if (is_hotbar_slot(*selected)) {
            const auto maximum = queries.maximum_health(queries.context);
            const auto current = queries.current_health(queries.context);
            if (maximum && current) {
                const float health = sampled_health(*current, true);
                const float max_health = sampled_health(*maximum, false);
                if (!(health >= max_health || health == last_health_ || health >= threshold)) {
                    last_health_ = health;
                    armed_ = true;
                }
            }
        }
    } else if (options.health_threshold <= 19) {
        const auto current = queries.current_health(queries.context);
        if (!current || sampled_health(*current, true) >= threshold) {
            return std::nullopt;
        }
    }
    if (!armed_) {
        return std::nullopt;
    }
    const int32_t stew = queries.stew_slot(queries.context);
    if (!is_hotbar_slot(stew)) {
        return std::nullopt;
    }
    if (!selected || *selected == no_slot) {
        selected = queries.selected_slot(queries.context);
    }
    if (*selected != stew) {
        if (saved_slot_ == no_slot) {
            saved_slot_ = *selected;
        }
        last_stew_slot_ = stew;
    }

    MushroomStewPlan plan{stew, *selected, start_delay(options.delay_ticks, queries), 0};
    plan.use_up_ms = plan.use_down_ms + event_delay(queries);
    int64_t after_use = plan.use_up_ms;
    if (options.drop_bowl) {
        plan.drop_ms = after_use + event_delay(queries);
        after_use = *plan.drop_ms + tick_millis;
    }
    const int32_t weapon = queries.restore_weapon_slot(queries.context);
    const int32_t restore = weapon == no_slot ? *selected : weapon;
    if (restore != no_slot && restore != stew) {
        const int64_t delay = after_use + event_delay(queries);
        if (is_hotbar_slot(restore)) {
            plan.restore = MushroomStewRestore{restore, delay};
        }
    }
    armed_ = false;
    return plan;
}

}
