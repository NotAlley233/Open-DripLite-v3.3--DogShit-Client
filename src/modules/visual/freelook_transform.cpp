#include "freelook_transform.hpp"

#include <cmath>

namespace opendrip {

float ViewRotationMatch::display_angle(ViewRotation display) const noexcept {
    return axis == ViewRotationAxis::yaw ? display.yaw + 180.0f : display.pitch;
}

void ViewOverrideTransform::begin() noexcept {
    end();
    active_ = true;
    rearm();
}

void ViewOverrideTransform::rearm() noexcept {
    if (active_) {
        translated_ = false;
        pitch_.pending = yaw_.pending = true;
    }
}

void ViewOverrideTransform::end() noexcept {
    *this = {};
}

bool ViewOverrideTransform::needs_translation(float x, float y, float z,
                                             const std::optional<ViewDistances>& distances) const noexcept {
    if (!active_) {
        return false;
    }
    if (x != 0.0f || y != 0.0f) {
        return translated_ || (x == 8.0f && y == 8.0f && z == 8.0f);
    }
    if (translated_ || !distances) {
        return false;
    }
    const float residual = static_cast<float>(static_cast<double>(z) + distances->physical);
    return static_cast<double>(std::fabs(residual)) < 0.05;
}

ViewTranslationMatch ViewOverrideTransform::translate(float x, float y, float z,
                                                      const std::optional<ViewDistances>& distances) noexcept {
    if (!needs_translation(x, y, z, distances)) {
        return {};
    }
    if (x != 0.0f || y != 0.0f) {
        translated_ = false;
        return {std::nullopt, x == 8.0f && y == 8.0f && z == 8.0f};
    }
    translated_ = true;
    return {ViewTranslationCorrection{-z, -static_cast<float>(distances->display)}, false};
}

std::optional<ViewRotationMatch> ViewOverrideTransform::rotate(float angle, float x, float y,
                                                              ViewRotation host_interpolated,
                                                              ViewRotation physical) noexcept {
    if (!needs_rotation(x, y)) {
        return std::nullopt;
    }
    const bool yaw = y == 1.0f && yaw_.pending;
    const float expected = yaw ? host_interpolated.yaw + 180.0f : host_interpolated.pitch;
    if (angle != expected) {
        return std::nullopt;
    }

    auto& state = yaw ? yaw_ : pitch_;
    state.pending = false;
    ViewRotationMatch match{yaw ? ViewRotationAxis::yaw : ViewRotationAxis::pitch, -expected, std::nullopt};
    if (!state.physical_written) {
        float physical_angle = yaw ? physical.yaw : physical.pitch;
        if (yaw) {
            while (physical_angle < 0.0f) {
                const float next = physical_angle + 360.0f;
                if (next == physical_angle) {
                    return match;
                }
                physical_angle = next;
            }
        }
        state.physical_written = true;
        match.physical_angle = physical_angle;
    }
    return match;
}

}
