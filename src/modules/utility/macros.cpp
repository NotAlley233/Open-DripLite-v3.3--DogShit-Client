#include "macros.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>

namespace opendrip {
namespace {

constexpr int32_t no_slot = -1;
constexpr uint64_t long_press_millis = 1650;

struct ItemIds {
    std::array<int32_t, 5> by_action;
    int32_t alternate_action_two;
};

constexpr std::array item_version_boundaries{29, 32, 37, 41, 44, 45, 46, 48, 50, 52, 54};
constexpr std::array<ItemIds, item_version_boundaries.size() + 1> item_ids{{
    {{0x15a, 0x14c, 0x170, 0x142, 0x302}, 0x158},
    {{0x26e, 0x259, 0x2aa, 0x24b, 0x303}, 0x26c},
    {{0x2ac, 0x29a, 0x2e8, 0x28a, 0x346}, 0x2aa},
    {{0x31d, 0x30c, 0x35a, 0x2fe, 0x3bb}, 0x31a},
    {{0x344, 0x331, 0x381, 0x322, 0x3e6}, 0x340},
    {{0x360, 0x34d, 0x39d, 0x333, 0x407}, 0x35c},
    {{0x377, 0x364, 0x3b4, 0x348, 0x41f}, 0x373},
    {{0x37b, 0x368, 0x3b8, 0x34c, 0x423}, 0x377},
    {{0x3a0, 0x38d, 0x3de, 0x371, 0x44a}, 0x39c},
    {{0x3a3, 0x390, 0x3e1, 0x374, 0x451}, 0x39f},
    {{0x3cb, 0x3a8, 0x409, 0x38a, 0x47b}, 0x3b7},
    {{0x3d4, 0x3b1, 0x412, 0x393, 0x484}, 0x3c0},
}};

void schedule_right(const Module26Host& host, bool pressed, uint64_t delay) {
    if (host.schedule_right) {
        host.schedule_right(host.context, pressed, delay);
    }
}

void schedule_slot(const Module26Host& host, int32_t slot, uint64_t delay) {
    if (host.schedule_slot && slot >= 0 && slot < 9) {
        host.schedule_slot(host.context, slot, delay);
    }
}

}

bool module26_matches_item(int32_t version, int32_t action, int32_t id) noexcept {
    if (action < 1 || action > 5) {
        return false;
    }
    const auto entry = std::upper_bound(item_version_boundaries.begin(), item_version_boundaries.end(), version);
    const auto& ids = item_ids[static_cast<std::size_t>(entry - item_version_boundaries.begin())];
    return id == ids.by_action[static_cast<std::size_t>(action - 1)] ||
           (action == 2 && id == ids.alternate_action_two);
}

Module26::Module26(uint32_t seed) noexcept : random_(seed) {}

double Module26::random_unit() noexcept {
    const double low = static_cast<double>(random_());
    const double high = static_cast<double>(random_());
    return (high * 0x1p32 + low) * 0x1p-64;
}

uint64_t Module26::sample_delay(uint64_t width, uint64_t minimum, uint64_t maximum) noexcept {
    const double sample = random_unit() * static_cast<double>(width) + static_cast<double>(minimum);
    return std::clamp(static_cast<uint64_t>(sample), minimum, maximum);
}

int32_t Module26::sample_repeat_delay(int32_t setting) noexcept {
    const int32_t low = std::max(100, setting) - 50;
    const int32_t high = static_cast<int32_t>(static_cast<uint32_t>(setting) + 25u);
    const int32_t width = static_cast<int32_t>(static_cast<uint32_t>(high) - static_cast<uint32_t>(low));
    const double sample = static_cast<double>(width) * random_unit() + static_cast<double>(low);
    constexpr int32_t minimum = std::numeric_limits<int32_t>::min();
    constexpr double upper_bound = -static_cast<double>(minimum);
    const int32_t delay = sample >= minimum && sample < upper_bound ? static_cast<int32_t>(sample) : minimum;
    return std::min(std::max(delay, low), high);
}

bool Module26::key(const Module26Options& options, int32_t key, bool was_down, bool pressed) noexcept {
    constexpr std::array<int32_t, 6> priority{2, 1, 3, 4, 5, 6};
    for (const int32_t action : priority) {
        if (options.action_keys[static_cast<std::size_t>(action - 1)] == key) {
            state_.action = pressed && !was_down ? action : 0;
            if (!pressed) {
                state_.field_aa0 = false;
            }
            return true;
        }
    }
    return false;
}

void Module26::reset(const Module26Host& host) {
    state_.action = 0;
    state_.last_slot = no_slot;
    state_.saved_slot = no_slot;
    if (state_.right_held && host.post_right) {
        host.post_right(host.context, false);
    }
    state_.right_held = false;
}

void Module26::set_right_held(const Module26Host& host, bool pressed) {
    if (host.post_right && host.post_right(host.context, pressed)) {
        state_.right_held = pressed;
    }
}

void Module26::phase_one(const Module26Options& options, const Module26Frame& frame, const Module26Host& host) {
    if (!frame.interactable || !frame.player_available || !frame.world_available || !frame.settings_available) {
        reset(host);
        return;
    }
    if (!host.inventory_available || !host.inventory_available(host.context) || state_.action == 0) {
        return;
    }

    const int32_t action = state_.action;
    if (action == 6 && options.health_threshold <= 19) {
        const auto health = host.health ? host.health(host.context) : std::nullopt;
        if (!health || *health >= static_cast<float>(options.health_threshold)) {
            return;
        }
    }

    const int32_t slot = host.find_slot ? host.find_slot(host.context, action) : no_slot;
    if (slot == no_slot) {
        return;
    }
    const auto selected = host.selected_slot ? host.selected_slot(host.context) : std::nullopt;
    const bool has_cooldown = action == 4 || action == 6;
    if (!selected || (has_cooldown && state_.cooldown_until > frame.now)) {
        return;
    }

    const bool changed_slot = *selected != slot;
    if (changed_slot) {
        if (state_.saved_slot == no_slot) {
            state_.saved_slot = *selected;
        }
        if (host.select_slot) {
            host.select_slot(host.context, slot);
        }
        state_.last_slot = slot;
        if (action == 6) {
            state_.switched_for_health = true;
        }
    }

    schedule_right(host, true, 0);
    const uint64_t release = action == 4 ? long_press_millis : sample_delay(50, 25, 75);
    schedule_right(host, false, release);

    uint64_t finish = release;
    if (action == 1) {
        finish += static_cast<uint64_t>(sample_repeat_delay(options.repeat_delay));
        if (changed_slot) {
            schedule_slot(host, *selected, finish);
        } else {
            schedule_right(host, true, finish);
            schedule_right(host, false, finish + sample_delay(50, 25, 75));
        }
    } else if (changed_slot) {
        finish += action == 4 ? sample_delay(35, 50, 85) : sample_delay(60, 25, 85);
        schedule_slot(host, *selected, finish);
    }
    if (has_cooldown) {
        state_.cooldown_until = frame.now + finish;
    }
    state_.action = 0;
}

}
