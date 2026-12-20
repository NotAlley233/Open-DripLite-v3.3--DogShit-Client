#include "auto_item.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace opendrip {

std::optional<std::size_t> select_blocking_axe_target(const BlockingAxeFrame& frame) noexcept {
    constexpr double pi = 3.141592653589793;
    std::optional<std::size_t> target;
    float best_yaw = std::numeric_limits<float>::max();
    for (std::size_t index = 0; index < frame.players.size(); ++index) {
        const auto& candidate = frame.players[index];
        if (candidate.local_player || candidate.dead || candidate.health <= 0.0f) {
            continue;
        }
        const double dx = candidate.position[0] - frame.position[0];
        const double dy = frame.position[1] - candidate.position[1];
        const double dz = candidate.position[2] - frame.position[2];
        const auto target_yaw = static_cast<float>(std::atan2(dz, dx) * 180.0 / pi - 90.0);
        float delta_yaw = std::fmod(frame.yaw - target_yaw, 360.0f);
        if (delta_yaw >= 180.0f) {
            delta_yaw -= 360.0f;
        } else if (delta_yaw < -180.0f) {
            delta_yaw += 360.0f;
        }
        if (delta_yaw > 30.0f || (dy * dy + dx * dx) + dz * dz > 36.0 || !(delta_yaw < best_yaw)) {
            continue;
        }
        target = index;
        best_yaw = delta_yaw;
    }
    return target;
}

int32_t select_blocking_axe(const BlockingAxeOptions& options, const BlockingAxeFrame& frame) noexcept {
    const auto selected = select_blocking_axe_target(frame);
    if (!selected) {
        return blocking_axe_restore;
    }
    const auto& target = frame.players[*selected];
    if (!target.blocking || (options.exclude_listed && target.listed) ||
        (options.exclude_teammates && target.teammate) || (options.exclude_classified && target.classified)) {
        return blocking_axe_restore;
    }
    const auto slot = std::find(frame.usable_axes.begin(), frame.usable_axes.end(), true);
    return slot == frame.usable_axes.end() ? blocking_axe_no_slot :
        static_cast<int32_t>(slot - frame.usable_axes.begin());
}

std::optional<int32_t> BlockingAxe::apply(int32_t decision, int32_t selected_slot) noexcept {
    active_ = decision >= 0;
    if (active_) {
        if (saved_slot_ == blocking_axe_no_slot) {
            saved_slot_ = selected_slot;
        }
        return decision;
    }
    if (decision == blocking_axe_restore && saved_slot_ != blocking_axe_no_slot) {
        const auto restore = saved_slot_;
        saved_slot_ = blocking_axe_no_slot;
        return restore;
    }
    return std::nullopt;
}

void BlockingAxe::reset() noexcept {
    clear();
    saved_slot_ = blocking_axe_no_slot;
}

}
