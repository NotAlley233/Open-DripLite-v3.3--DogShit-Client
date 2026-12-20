#pragma once

#include <cstdint>

namespace opendrip {

struct ViewRotation {
    float yaw;
    float pitch;
};

enum class ViewRotationAxis { pitch, yaw };

class ViewOverride {
public:
    void activate(ViewRotation physical) noexcept;
    void add_motion(int32_t x, int32_t y) noexcept;
    void add_physical_turn(float x, float y) noexcept;
    bool has_pending_motion(ViewRotationAxis axis) const noexcept {
        return (axis == ViewRotationAxis::yaw ? pending_x_ : pending_y_) != 0;
    }
    ViewRotation update_display(ViewRotationAxis axis, float sensitivity, bool clamp_pitch) noexcept;
    void reset() noexcept;

    ViewRotation physical() const noexcept { return physical_; }
    ViewRotation display() const noexcept { return display_; }

private:
    ViewRotation physical_{};
    ViewRotation display_{};
    uint32_t pending_x_ = 0;
    uint32_t pending_y_ = 0;
};

}
