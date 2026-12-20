#include "freelook.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {

void ViewOverride::add_physical_turn(float x, float y) noexcept {
    physical_.yaw += x;
    physical_.pitch -= y;
}
namespace {

float signed_motion(uint32_t value) noexcept {
    constexpr int64_t modulus = int64_t{1} << 32;
    return static_cast<float>(value < modulus / 2 ? value : value - modulus);
}

}

void ViewOverride::activate(ViewRotation physical) noexcept {
    physical_ = display_ = physical;
    pending_x_ = pending_y_ = 0;
}

void ViewOverride::add_motion(int32_t x, int32_t y) noexcept {
    pending_x_ += static_cast<uint32_t>(x);
    pending_y_ += static_cast<uint32_t>(y);
}

ViewRotation ViewOverride::update_display(ViewRotationAxis axis, float sensitivity, bool clamp_pitch) noexcept {
    const float adjusted = 0.6f * sensitivity + 0.2f;
    const float factor = adjusted * adjusted * adjusted * 8.0f * 0.15f;
    if (axis == ViewRotationAxis::yaw && pending_x_) {
        const float yaw = std::fmod(display_.yaw + signed_motion(pending_x_) * factor, 360.0f);
        display_.yaw = yaw >= 180.0f ? yaw - 360.0f : yaw < -180.0f ? yaw + 360.0f : yaw;
        pending_x_ = 0;
    }
    if (axis == ViewRotationAxis::pitch && pending_y_) {
        display_.pitch += signed_motion(pending_y_) * factor;
        if (clamp_pitch) {
            display_.pitch = std::clamp(display_.pitch, -90.0f, 90.0f);
        }
        pending_y_ = 0;
    }
    return display_;
}

void ViewOverride::reset() noexcept {
    *this = {};
}

}
