#include "chest_stealer_transfer.hpp"

#include "../shared/container_input.hpp"

#include <algorithm>
#include <limits>

namespace opendrip {
namespace {

constexpr int32_t local_inventory_size = 36;
constexpr int32_t forward_binding = 2;
constexpr int32_t inventory_binding = 10;
constexpr int32_t escape_key = 0x1b;
constexpr int32_t shift_key = 0xa0;
constexpr int32_t shift_scan = 0x2a;
constexpr int32_t left_button = 1;
constexpr int32_t no_filter = -1;
constexpr int32_t slot_click_filter = 3;
constexpr int32_t hotbar_filter = 4;
constexpr uint64_t key_pulse_ms = 50;

bool ready(const Module15TransferFrame& frame) noexcept {
    return frame.has_player && frame.has_world && frame.has_settings;
}

bool container_visible(const Module15TransferFrame& frame) noexcept {
    return frame.container_open && !frame.inventory_open;
}

bool supported_container(const Module15TransferQueries& host) {
    return host.supported_container && host.supported_container(host.context);
}

bool eligible(const Module15TransferOptions& options, const Module15TransferFrame& frame,
              const Module15TransferQueries& host) {
    return container_visible(frame) && supported_container(host) &&
           (!options.title_filter || !host.matches_container_title || host.matches_container_title(host.context).value_or(true));
}

bool local_inventory(const Module15TransferQueries& host) {
    return host.inventory_stack && host.inventory_available && host.inventory_available(host.context);
}

bool inventory_has_space(const Module15TransferQueries& host, int32_t slot, const Module15TransferStack& stack) {
    return host.inventory_has_space ? host.inventory_has_space(host.context, slot) : stack.count < stack.maximum_count;
}

bool can_accept(const Module15TransferQueries& host, int32_t candidate_id) {
    for (int32_t slot = 0; slot < local_inventory_size; ++slot) {
        const auto existing = host.inventory_stack(host.context, slot);
        if (!existing.present || existing.registry_id == 0 ||
            (existing.registry_id == candidate_id && inventory_has_space(host, slot, existing))) {
            return true;
        }
    }
    return false;
}

int32_t virtual_key(const Module15TransferQueries& host, int32_t logical_slot) {
    return host.binding_virtual_key ? host.binding_virtual_key(host.context, logical_slot) : 0;
}

uint64_t clock_ms(const Module15TransferFrame& frame, const Module15TransferQueries& host) {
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

uint64_t container_delay(const Module15TransferFrame& frame, int32_t attempts) noexcept {
    return attempts > 0 ? unsigned_truncate(frame.partial_tick * 50.0f) + 10 : 0;
}

uint64_t transfer_delay(int32_t speed, const Module15TransferQueries& host) {
    const auto twice_speed = static_cast<uint32_t>(speed) * 2;
    const auto low_step = std::max(1, static_cast<int32_t>(19u - twice_speed) / 2);
    const auto high_step = std::max(1, static_cast<int32_t>(21u - twice_speed) / 2);
    const auto low = static_cast<uint64_t>(low_step) * 10;
    const auto high = static_cast<uint64_t>(high_step) * 10;
    const auto unit = host.random_unit ? host.random_unit(host.context) : 0.0;
    const auto sampled = unsigned_truncate(static_cast<double>(high - low) * unit + static_cast<double>(low));
    return std::min(std::max(sampled, low), high) + static_cast<uint64_t>(low_step) * 5;
}

void set_filter(const Module15TransferQueries& host, int32_t key, int32_t value) {
    if (host.set_filter) {
        host.set_filter(host.context, key % 128, value);
    }
}

void schedule_key(const Module15TransferQueries& host, ContainerKeyRoute route, int32_t key,
                  bool pressed, uint64_t delay_ms) {
    if (host.schedule_key) {
        host.schedule_key(host.context, route, key, pressed, delay_ms);
    }
}

bool key_down(const Module15TransferQueries& host, int32_t key) {
    return host.key_down && host.key_down(host.context, key);
}

}

void Module15Transfer::phase2(const Module15TransferOptions& options, const Module15TransferFrame& frame,
                              const Module15TransferQueries& host) {
    if (!ready(frame)) {
        return;
    }
    for (std::size_t slot = 0; slot < hotbar_keys_.size(); ++slot) {
        hotbar_keys_[slot] = virtual_key(host, 0x1000 + static_cast<int32_t>(slot));
    }
    inventory_key_ = virtual_key(host, inventory_binding);
    forward_key_ = virtual_key(host, forward_binding);

    active_ = eligible(options, frame, host);
    if (!active_) {
        close_requested_ = false;
    }
    visited_.fill(false);
    attempts_ = 0;
    capacity_ = 0;
    if (local_inventory(host)) {
        for (int32_t slot = 0; slot < local_inventory_size; ++slot) {
            const auto stack = host.inventory_stack(host.context, slot);
            if (!stack.present || stack.empty ||
                (can_accept(host, stack.registry_id) && inventory_has_space(host, slot, stack))) {
                ++capacity_;
            }
        }
    }
}

void Module15Transfer::phase5(const Module15TransferOptions& options, const Module15TransferFrame& frame,
                              const Module15TransferQueries& host) {
    if (!ready(frame)) {
        return;
    }
    if (!active_) {
        clear_action(frame, host);
        if (frame.version <= 22 && !resumed_forward_ && forward_key_ > 0 &&
            step_started_ms_ + step_delay_ms_ <= clock_ms(frame, host)) {
            if (key_down(host, forward_key_)) {
                schedule_key(host, ContainerKeyRoute::logical, forward_binding, true, 0);
            }
            resumed_forward_ = true;
        }
        return;
    }
    if (!container_visible(frame)) {
        end_plan();
        close_requested_ = false;
        return;
    }
    if (!has_plan_) {
        std::vector<Module15Item> source, inventory;
        if (!supported_container(host) || !host.read_plan || !host.read_plan(host.context, source, inventory)) {
            end_plan();
            return;
        }
        plan_.build(source, inventory, options.plan);
        has_plan_ = true;
    }

    if (options.shift_click) {
        if (!physical_shift_down_ && !synthetic_shift_down_) {
            if (host.send_shift) {
                host.send_shift(host.context, frame.modern_input, true);
            }
            synthetic_shift_down_ = true;
            if (frame.modern_input) {
                step_started_ms_ = clock_ms(frame, host);
                step_delay_ms_ = key_pulse_ms;
            }
        }
        set_hotbar_filters(host, hotbar_filter);
    }
    if (step_started_ms_ + step_delay_ms_ > clock_ms(frame, host)) {
        return;
    }
    if (attempts_ < capacity_ && transfer_next(options, frame, host)) {
        ++attempts_;
        const auto delay = transfer_delay(options.speed, host);
        step_started_ms_ = clock_ms(frame, host);
        step_delay_ms_ = delay;
        return;
    }

    end_plan();
    if (options.shift_click) {
        clear_action(frame, host);
    }
    if (eligible(options, frame, host)) {
        close_container(frame, host);
    }
    step_started_ms_ = clock_ms(frame, host);
    step_delay_ms_ = key_pulse_ms;
}

void Module15Transfer::end_plan() noexcept {
    plan_.clear();
    has_plan_ = false;
    active_ = false;
    resumed_forward_ = false;
}

bool Module15Transfer::transfer_next(const Module15TransferOptions& options, const Module15TransferFrame& frame,
                                     const Module15TransferQueries& host) {
    if (!eligible(options, frame, host) || !host.menu_available || !host.menu_available(host.context) ||
        !host.menu_stack || !local_inventory(host)) {
        return false;
    }
    while (const auto slot = plan_.take_next()) {
        if (*slot < 0 || static_cast<std::size_t>(*slot) >= visited_.size() || visited_[*slot]) {
            continue;
        }

        const auto stack = host.menu_stack(host.context, *slot);
        if (!stack.present || stack.empty || !can_accept(host, stack.registry_id)) {
            return false;
        }
        if (*slot != last_menu_slot_) {
            visited_[*slot] = true;
            if (options.shift_click) {
                set_filter(host, left_button, slot_click_filter);
            }
            if (host.transfer_slot) {
                host.transfer_slot(host.context, *slot, options.shift_click);
            }
            last_menu_slot_ = *slot;
        }
        return true;
    }
    return false;
}

void Module15Transfer::set_hotbar_filters(const Module15TransferQueries& host, int32_t value) {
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

void Module15Transfer::clear_action(const Module15TransferFrame& frame, const Module15TransferQueries& host) {
    delayed_shift_release_ = false;
    if (synthetic_shift_down_) {
        synthetic_shift_down_ = false;
        if (attempts_ > 0) {
            schedule_key(host, ContainerKeyRoute::window_alt, frame.modern_input ? shift_scan : shift_key, false,
                         container_delay(frame, attempts_));
            delayed_shift_release_ = true;
        } else if (host.send_shift) {
            host.send_shift(host.context, frame.modern_input, false);
        }
    }
    last_menu_slot_ = -1;
    set_filter(host, left_button, no_filter);
    set_hotbar_filters(host, no_filter);
    if (inventory_key_ != -1) {
        set_filter(host, inventory_key_, no_filter);
    }
}

void Module15Transfer::close_container(const Module15TransferFrame& frame, const Module15TransferQueries& host) {
    auto delay = container_delay(frame, attempts_);
    if (delayed_shift_release_) {
        delay += 100;
        delayed_shift_release_ = false;
    }
    if (!close_requested_) {
        if (frame.modern_input) {
            schedule_key(host, ContainerKeyRoute::logical_scan, inventory_binding, true, delay);
            schedule_key(host, ContainerKeyRoute::logical_scan, inventory_binding, false, delay + key_pulse_ms);
        } else if (frame.version <= 24) {
            schedule_key(host, ContainerKeyRoute::window, escape_key, true, delay);
            schedule_key(host, ContainerKeyRoute::window, escape_key, false, delay + key_pulse_ms);
        }
        close_requested_ = true;
    }
    if (host.hotbar_weapon_slot) {
        const auto slot = host.hotbar_weapon_slot(host.context);
        if (slot >= 0 && slot < static_cast<int32_t>(hotbar_keys_.size())) {
            schedule_key(host, ContainerKeyRoute::hotbar, slot, true, delay + key_pulse_ms);
        }
    } else if (local_inventory(host)) {
        for (int32_t slot = 0; slot < static_cast<int32_t>(hotbar_keys_.size()); ++slot) {
            const auto item = host.inventory_stack(host.context, slot);
            if (item.present && item.restore_class) {
                schedule_key(host, ContainerKeyRoute::hotbar, slot, true, delay + key_pulse_ms);
                break;
            }
        }
    }
}

void Module15Transfer::deactivate(const Module15TransferFrame& frame, const Module15TransferQueries& host) {
    clear_action(frame, host);
}

void Module15Transfer::key_event(int32_t virtual_key, bool pressed) noexcept {
    if ((virtual_key & ~1) == shift_key) {
        physical_shift_down_ = pressed;
    }
}

}
