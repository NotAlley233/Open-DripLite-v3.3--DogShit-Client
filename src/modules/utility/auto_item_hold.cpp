#include "auto_item_hold.hpp"

#include <cmath>

namespace opendrip {
namespace {

int32_t age_difference(int32_t current, int32_t previous) noexcept {
    return static_cast<int32_t>(static_cast<uint32_t>(current) - static_cast<uint32_t>(previous));
}

bool target_faces_player(const BlockingAxeHoldAim& aim) noexcept {
    constexpr double pi = 3.141592653589793;
    const auto x = aim.player_x - aim.target_x;
    const auto z = aim.player_z - aim.target_z;
    const float yaw = static_cast<float>(std::atan2(z, x) * 180.0 / pi) - 90.0f;
    float difference = std::fmod(yaw - aim.target_yaw, 360.0f);
    if (difference > 180.0f) {
        difference -= 360.0f;
    }
    if (difference < -180.0f) {
        difference += 360.0f;
    }
    return std::abs(difference) <= 75.0f;
}

} // namespace

BlockingAxeHoldAction BlockingAxeHold::step(int32_t duration_millis, const BlockingAxeHoldQueries& queries) {
    if (!queries.eligible(queries.context)) {
        return reset();
    }
    const auto ages = queries.ages(queries.context);
    if (!ages) {
        return reset();
    }
    if (age_difference(ages->current, ages->last_attack) <= 1) {
        const auto aim = queries.aim(queries.context);
        if (!aim || !target_faces_player(*aim)) {
            return reset();
        }
    } else if (press_age_ == -1 || age_difference(ages->current, press_age_) >= duration_millis / 50) {
        return reset();
    }
    if (held_) {
        return BlockingAxeHoldAction::none;
    }
    press_age_ = ages->current;
    held_ = true;
    return BlockingAxeHoldAction::down;
}

BlockingAxeHoldAction BlockingAxeHold::release() noexcept {
    if (!held_) {
        return BlockingAxeHoldAction::none;
    }
    held_ = false;
    return BlockingAxeHoldAction::up;
}

BlockingAxeHoldAction BlockingAxeHold::reset() noexcept {
    press_age_ = -1;
    return release();
}

}
