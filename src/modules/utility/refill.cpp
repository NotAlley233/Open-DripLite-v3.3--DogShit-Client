#include "refill.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace opendrip {
namespace {

constexpr int32_t inventory_binding = 10;
constexpr int32_t forward_binding = 2;
constexpr int32_t escape_key = 0x1b;
constexpr int32_t left_shift_key = 0xa0;
constexpr int32_t left_shift_scan = 0x2a;
constexpr int32_t left_button = 1;
constexpr int32_t first_inventory_slot = 9;
constexpr int32_t local_inventory_size = 36;
constexpr int32_t shift_click_filter = 3;
constexpr int32_t blocked_key_filter = 4;
constexpr int32_t no_filter = -1;
constexpr int32_t no_slot = -1;
constexpr uint64_t key_pulse_ms = 50;

bool ready(const Module33RefillFrame& frame) noexcept {
    return frame.has_player && frame.has_world && frame.has_settings;
}

bool local_inventory(const Module33RefillQueries& host) {
    return host.inventory_available && host.inventory_available(host.context) && host.inventory_stack;
}

bool first_class_enabled(int32_t mode) noexcept {
    return mode == 0 || mode == 2;
}

bool second_class_enabled(int32_t mode) noexcept {
    return mode == 1 || mode == 2;
}

bool empty_local_slot(const Module33Stack& stack, int32_t version) noexcept {
    return !stack.present || (version >= 23 && stack.empty);
}

bool full_local_range(const Module33RefillQueries& host, int32_t begin, int32_t end,
                      int32_t version, bool accept_merge_class) {
    for (int32_t slot = begin; slot < end; ++slot) {
        if (host.inventory_slot_occupied) {
            if (!host.inventory_slot_occupied(host.context, slot, accept_merge_class)) {
                return false;
            }
            continue;
        }
        const auto stack = host.inventory_stack(host.context, slot);
        if (empty_local_slot(stack, version) || (accept_merge_class && stack.merge_class)) {
            return false;
        }
    }
    return true;
}

bool scarce_local_category(const Module33RefillQueries& host, bool second_class) {
    const auto matches = [&](int32_t slot) {
        if (host.inventory_category_matches) {
            return host.inventory_category_matches(host.context, slot, second_class);
        }
        const auto stack = host.inventory_stack(host.context, slot);
        return stack.present && (second_class ? stack.second : stack.first);
    };
    int32_t hotbar_slots = 0;
    for (int32_t slot = 0; slot < first_inventory_slot; ++slot) {
        hotbar_slots += matches(slot);
    }
    int32_t main_slots = 0;
    for (int32_t slot = first_inventory_slot; slot < local_inventory_size; ++slot) {
        main_slots += matches(slot);
    }
    return hotbar_slots <= 2 && main_slots > 0;
}

int32_t virtual_key(const Module33RefillQueries& host, int32_t logical_slot) {
    return host.binding_virtual_key ? host.binding_virtual_key(host.context, logical_slot) : 0;
}

uint64_t clock_ms(const Module33RefillFrame& frame, const Module33RefillQueries& host) {
    return host.clock_ms ? host.clock_ms(host.context) : frame.now_ms;
}

uint64_t unsigned_truncate(double value) noexcept {
    constexpr auto sign_bit = uint64_t{1} << 63;
    constexpr double limit = static_cast<double>(sign_bit);
    const auto as_signed = [](double input) {
        constexpr double signed_limit = static_cast<double>(uint64_t{1} << 63);
        return input >= -signed_limit && input < signed_limit
            ? static_cast<int64_t>(input) : std::numeric_limits<int64_t>::min();
    };
    const auto first = as_signed(value);
    return first < 0 ? static_cast<uint64_t>(first) | static_cast<uint64_t>(as_signed(value - limit))
                     : static_cast<uint64_t>(first);
}

uint64_t inventory_delay(const Module33RefillFrame& frame, int32_t attempts, uint64_t extra) noexcept {
    return attempts > 0 ? unsigned_truncate(frame.partial_tick * 50.0f) + extra : 0;
}

uint64_t refill_delay(int32_t speed, const Module33RefillQueries& host) {
    const auto twice_speed = static_cast<uint32_t>(speed) * 2;
    const auto low_step = std::max(1, static_cast<int32_t>(19u - twice_speed) / 2);
    const auto high_step = std::max(1, static_cast<int32_t>(21u - twice_speed) / 2);
    const auto low = static_cast<uint64_t>(low_step) * 10;
    const auto high = static_cast<uint64_t>(high_step) * 10;
    const auto unit = host.random_unit ? host.random_unit(host.context) : 0.0;
    const auto sampled = unsigned_truncate(static_cast<double>(high - low) * unit + static_cast<double>(low));
    return std::min(std::max(sampled, low), high) + static_cast<uint64_t>(low_step) * 5;
}

void set_filter(const Module33RefillQueries& host, int32_t key, int32_t value) {
    if (host.set_filter) {
        host.set_filter(host.context, key % 128, value);
    }
}

void schedule_key(const Module33RefillQueries& host, Module33KeyRoute route,
                  int32_t key, bool pressed, uint64_t delay_ms) {
    if (host.schedule_key) {
        host.schedule_key(host.context, route, key, pressed, delay_ms);
    }
}

void inventory_pulse(const Module33RefillQueries& host, Module33KeyRoute route,
                     int32_t key, uint64_t delay) {
    schedule_key(host, route, key, true, delay);
    schedule_key(host, route, key, false, delay + key_pulse_ms);
}

} // namespace

void Module33Refill::phase2(const Module33RefillOptions& options, const Module33RefillFrame& frame,
                            const Module33RefillQueries& host) {
    if (!ready(frame)) {
        return;
    }

    for (int32_t slot = 0; slot < first_inventory_slot; ++slot) {
        hotbar_keys_[slot] = virtual_key(host, 0x1000 + slot);
    }
    inventory_key_ = virtual_key(host, inventory_binding);
    forward_key_ = virtual_key(host, forward_binding);

    eligible_ = false;
    if ((frame.interactable || frame.inventory_open) && local_inventory(host) &&
        !full_local_range(host, 0, first_inventory_slot, frame.version, options.merge_stacks)) {
        const bool include_first = first_class_enabled(options.item_mode);
        const bool include_second = second_class_enabled(options.item_mode);
        const bool merge = options.merge_stacks && include_second;
        const bool full = full_local_range(host, first_inventory_slot, local_inventory_size, frame.version, merge);
        if (!full || !full_local_range(host, 0, first_inventory_slot, frame.version, false)) {
            for (int32_t slot = first_inventory_slot; slot < local_inventory_size; ++slot) {
                const auto stack = host.inventory_stack(host.context, slot);
                if (stack.present && ((include_second && stack.second) || (include_first && stack.first))) {
                    eligible_ = true;
                    break;
                }
            }
        }
    }

    visited_.fill(false);
    attempts_ = 0;
    capacity_ = 0;
    if (local_inventory(host)) {
        const bool merge = options.merge_stacks && second_class_enabled(options.item_mode);
        const bool full = full_local_range(host, first_inventory_slot, local_inventory_size, frame.version, merge);
        if (!full || !full_local_range(host, 0, first_inventory_slot, frame.version, false)) {
            for (int32_t slot = 0; slot < first_inventory_slot; ++slot) {
                const auto stack = host.inventory_stack(host.context, slot);
                if (!stack.present || stack.empty || (merge && stack.merge_class)) {
                    ++capacity_;
                }
            }
        }
    }
    if (!active_) {
        close_requested_ = false;
    }
}

void Module33Refill::key_event(const Module33RefillOptions& options, int32_t virtual_key,
                               bool pressed) noexcept {
    if (virtual_key == options.trigger_key && pressed && !active_ && eligible_) {
        active_ = true;
        may_open_inventory_ = true;
    }
    if ((virtual_key & ~1) == left_shift_key) {
        physical_shift_down_ = pressed;
    }
}

bool Module33Refill::eligible_for_automatic(const Module33RefillOptions& options,
                                             const Module33RefillFrame& frame,
                                             const Module33RefillQueries& host) {
    const auto health = frame.interactable && host.current_health
        ? host.current_health(host.context) : std::nullopt;
    if (!health) {
        automatic_waiting_ = false;
        return false;
    }

    const float current_health = std::isnan(*health) ? 20.0f : std::max(*health, 0.0f);
    double range = options.extended_range ? static_cast<double>(options.range) + 2.5 + 5.5 : 5.5;
    if (current_health <= 7.5f) {
        range += 2.5;
    }
    if (!host.nearby_player || !host.nearby_player(host.context, static_cast<float>(range)) ||
        !local_inventory(host)) {
        automatic_waiting_ = false;
        return false;
    }
    if (second_class_enabled(options.item_mode) && scarce_local_category(host, true)) {
        automatic_waiting_ = false;
        return true;
    }
    if (!first_class_enabled(options.item_mode) || !scarce_local_category(host, false)) {
        automatic_waiting_ = false;
        return false;
    }

    const auto now = clock_ms(frame, host);
    if (!automatic_waiting_) {
        automatic_started_ms_ = now;
        automatic_waiting_ = true;
        return false;
    }
    if (automatic_started_ms_ + 1000 > now) {
        return false;
    }
    automatic_waiting_ = false;
    return true;
}

bool Module33Refill::transfer_next(const Module33RefillOptions& options, const Module33RefillFrame& frame,
                                   const Module33RefillQueries& host) {
    if (!frame.inventory_open || !local_inventory(host) ||
        full_local_range(host, 0, first_inventory_slot, frame.version, options.merge_stacks) ||
        !host.menu_size || !host.menu_stack) {
        return false;
    }
    const auto size = host.menu_size(host.context);
    if (!size || *size > static_cast<int32_t>(visited_.size())) {
        return false;
    }
    const auto split = *size - (frame.version >= 17 ? 10 : 9);
    if (split <= first_inventory_slot) {
        return false;
    }

    const bool include_first = first_class_enabled(options.item_mode);
    const bool include_second = second_class_enabled(options.item_mode);
    int32_t chosen = no_slot;
    if (options.merge_stacks && include_second) {
        for (int32_t slot = first_inventory_slot; slot < split; ++slot) {
            const auto stack = host.menu_stack(host.context, slot);
            if (!stack.present || stack.registry_id == 0 || (stack.merge_class && stack.count < 64)) {
                for (int32_t source = split; source < *size; ++source) {
                    if (!visited_[source]) {
                        const auto candidate = host.menu_stack(host.context, source);
                        if (candidate.present && candidate.merge_class) {
                            chosen = source;
                            if (chosen != last_menu_slot_) {
                                --attempts_;
                            }
                            break;
                        }
                    }
                }
                break;
            }
        }
    }
    if (chosen == no_slot) {
        for (int32_t slot = first_inventory_slot; slot < split; ++slot) {
            if (!visited_[slot]) {
                const auto stack = host.menu_stack(host.context, slot);
                if (stack.present && ((include_second && stack.second) || (include_first && stack.first))) {
                    chosen = slot;
                    break;
                }
            }
        }
    }
    if (chosen == no_slot) {
        return false;
    }
    if (chosen != last_menu_slot_) {
        visited_[chosen] = true;
        if (options.shift_click) {
            set_filter(host, left_button, shift_click_filter);
        }
        if (host.transfer_slot) {
            host.transfer_slot(host.context, chosen, options.shift_click);
        }
        last_menu_slot_ = chosen;
    }
    return true;
}

void Module33Refill::set_hotbar_filters(const Module33RefillQueries& host, int32_t value) {
    const bool active = value != no_filter;
    if (filters_active_ == active) {
        return;
    }
    for (const auto key : hotbar_keys_) {
        if (key != 0) {
            set_filter(host, key, value);
        }
    }
    filters_active_ = active;
}

void Module33Refill::clear_action(const Module33RefillFrame& frame, const Module33RefillQueries& host) {
    delayed_shift_release_ = false;
    if (synthetic_shift_down_) {
        synthetic_shift_down_ = false;
        if (attempts_ > 0) {
            const auto key = frame.modern_input ? left_shift_scan : left_shift_key;
            schedule_key(host, Module33KeyRoute::window_alt, key, false,
                         inventory_delay(frame, attempts_, key_pulse_ms));
            delayed_shift_release_ = true;
        } else if (host.send_shift) {
            host.send_shift(host.context, frame.modern_input, false);
        }
    }
    last_menu_slot_ = no_slot;
    set_filter(host, left_button, no_filter);
    set_hotbar_filters(host, no_filter);
    if (inventory_key_ != -1) {
        set_filter(host, inventory_key_, no_filter);
    }
}

void Module33Refill::close_inventory(const Module33RefillFrame& frame, const Module33RefillQueries& host) {
    auto delay = inventory_delay(frame, attempts_, 10);
    if (delayed_shift_release_) {
        delay += 100;
        delayed_shift_release_ = false;
    }
    if (!close_requested_) {
        if (frame.modern_input) {
            inventory_pulse(host, Module33KeyRoute::logical_scan, inventory_binding, delay);
        } else if (frame.version <= 24) {
            inventory_pulse(host, Module33KeyRoute::window, escape_key, delay);
        }
        close_requested_ = true;
    }
    const auto released_ms = delay + key_pulse_ms;
    if (forward_key_ > 0 && host.key_down && host.key_down(host.context, forward_key_)) {
        schedule_key(host, Module33KeyRoute::logical, forward_binding, true, released_ms);
    }
    if (host.hotbar_weapon_slot) {
        const auto slot = host.hotbar_weapon_slot(host.context);
        if (slot >= 0 && slot < first_inventory_slot) {
            schedule_key(host, Module33KeyRoute::hotbar, slot, true, released_ms);
        }
    } else if (local_inventory(host)) {
        for (int32_t slot = 0; slot < first_inventory_slot; ++slot) {
            const auto stack = host.inventory_stack(host.context, slot);
            if (stack.present && stack.restore_class) {
                schedule_key(host, Module33KeyRoute::hotbar, slot, true, released_ms);
                break;
            }
        }
    }
}

void Module33Refill::phase5(const Module33RefillOptions& options, const Module33RefillFrame& frame,
                            const Module33RefillQueries& host) {
    if (!ready(frame)) {
        return;
    }
    if (!active_) {
        opened_inventory_ = false;
        may_open_inventory_ = true;
        clear_action(frame, host);
        if (options.automatic && eligible_ && eligible_for_automatic(options, frame, host)) {
            active_ = true;
        }
        return;
    }
    if (!frame.inventory_open) {
        close_requested_ = false;
        if (!may_open_inventory_) {
            active_ = false;
            opened_inventory_ = false;
            if (options.shift_click) {
                clear_action(frame, host);
            }
        } else if (!opened_inventory_) {
            inventory_pulse(host, Module33KeyRoute::logical, inventory_binding,
                            inventory_delay(frame, attempts_, 10));
            opened_inventory_ = true;
        }
        return;
    }

    may_open_inventory_ = false;
    if (options.shift_click) {
        if (!physical_shift_down_ && !synthetic_shift_down_) {
            if (host.send_shift) {
                host.send_shift(host.context, frame.modern_input, true);
            }
            synthetic_shift_down_ = true;
            if (frame.modern_input) {
                step_started_ms_ = clock_ms(frame, host);
                step_delay_ms_ = 50;
            }
        }
        set_hotbar_filters(host, blocked_key_filter);
    }

    if (step_started_ms_ + step_delay_ms_ > clock_ms(frame, host)) {
        return;
    }
    if (attempts_ < capacity_ && transfer_next(options, frame, host)) {
        ++attempts_;
        const auto delay = refill_delay(options.speed, host);
        step_started_ms_ = clock_ms(frame, host);
        step_delay_ms_ = delay;
        return;
    }

    active_ = false;
    if (options.shift_click) {
        clear_action(frame, host);
    }
    if (opened_inventory_) {
        close_inventory(frame, host);
        opened_inventory_ = false;
    }
    step_started_ms_ = clock_ms(frame, host);
    step_delay_ms_ = 50;
}

void Module33Refill::deactivate(const Module33RefillFrame& frame, const Module33RefillQueries& host) {
    clear_action(frame, host);
    visited_.fill(false);
    attempts_ = 0;
}

} // namespace opendrip
