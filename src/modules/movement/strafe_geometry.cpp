#include "strafe_geometry.hpp"

#include <cmath>

namespace opendrip {
namespace {

float wrap_yaw(float yaw) noexcept {
    yaw = std::fmod(yaw, 360.0f);
    if (yaw >= 180.0f) {
        yaw -= 360.0f;
    } else if (yaw < -180.0f) {
        yaw += 360.0f;
    }
    return yaw;
}

int32_t age_difference(int32_t age, int32_t previous_age) noexcept {
    return static_cast<int32_t>(static_cast<uint32_t>(age) - static_cast<uint32_t>(previous_age));
}

double horizontal_offset(double origin, double target) noexcept {
    constexpr double half_width = static_cast<double>(0.1f);
    const double low = target - half_width;
    const double high = target + half_width;
    const double bounded_low = low > origin ? low : origin;
    return (high < bounded_low ? high : bounded_low) - origin;
}

}

bool module36_candidate_in_range(const Module36Player& player, const Module36Target& target,
                                 float bearing, float range) noexcept {
    constexpr double pi = 3.141592653589793;
    const double dx = target.position[0] - player.position[0];
    const double dy = player.position[1] - target.position[1];
    const double dz = target.position[2] - player.position[2];
    const float target_yaw = static_cast<float>(std::atan2(dz, dx) * 180.0 / pi - 90.0);
    if (bearing > 0.0f && wrap_yaw(player.yaw - target_yaw) > bearing) {
        return false;
    }

    const double distance_squared = (dy * dy + dx * dx) + dz * dz;
    const float range_squared = range * range;
    return !(distance_squared > static_cast<double>(range_squared));
}

int Module36Geometry::movement_mask(const Module36Player& player, const Module36Target* target,
                                    float range, bool excluded) noexcept {
    if (target && excluded) {
        pivot_latched_ = false;
        return 1;
    }
    if (pivot_age_ == 0) {
        pivot_age_ = player.age;
    } else if (age_difference(player.age, pivot_age_) >= 6 && !pivot_latched_ && target &&
               age_difference(player.age, player.last_attack_age) <= 2 && target->hurt_time == 0) {
        pivot_age_ = player.age;
        pivot_latched_ = true;
        return 0x12;
    }

    if (!target || std::abs(target->position[1] - player.position[1]) > 2.0) {
        pivot_latched_ = false;
        return 1;
    }

    const float reach = range + 0.1f;
    const float outer = std::fmax(1.4f + reach, 4.5f);
    const double dx = horizontal_offset(player.position[0], target->position[0]);
    const double dz = horizontal_offset(player.position[2], target->position[2]);
    const double distance_squared = dx * dx + dz * dz;
    if (distance_squared > static_cast<double>(outer * outer)) {
        pivot_latched_ = false;
        return 1;
    }

    if (!(static_cast<double>(reach * reach) >= distance_squared)) {
        return 1;
    }
    if (target->hurt_time > 5) {
        return 0x12;
    }
    const double inner = static_cast<double>(reach) - 0.75;
    return target->hurt_time >= 4 || !(inner * inner >= distance_squared) ? 0x14 : 0x0c;
}

}
