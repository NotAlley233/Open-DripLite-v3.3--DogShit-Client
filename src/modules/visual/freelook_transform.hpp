#pragma once

#include "freelook_distance.hpp"

#include <optional>

namespace opendrip {

struct ViewTranslationCorrection {
    float undo_z;
    float display_z;
};

struct ViewTranslationMatch {
    std::optional<ViewTranslationCorrection> correction;
    bool sync_renderer = false;
};

struct ViewRotationMatch {
    ViewRotationAxis axis;
    float undo_angle;
    std::optional<float> physical_angle;

    float display_angle(ViewRotation display) const noexcept;
};

class ViewOverrideTransform {
public:
    void begin() noexcept;
    void rearm() noexcept;
    void end() noexcept;
    // Reject no-op transforms before walking the Java camera stack. An off-axis
    // translation can still reset an earlier match, even if it has no correction.
    bool needs_translation(float x, float y, float z, const std::optional<ViewDistances>& distances) const noexcept;
    bool needs_rotation(float x, float y) const noexcept {
        return active_ && translated_ && ((y == 1.0f && yaw_.pending) || (x == 1.0f && pitch_.pending));
    }
    ViewTranslationMatch translate(float x, float y, float z, const std::optional<ViewDistances>& distances) noexcept;
    std::optional<ViewRotationMatch> rotate(float angle, float x, float y, ViewRotation host_interpolated,
                                           ViewRotation physical) noexcept;

private:
    struct AxisState {
        bool pending = false;
        bool physical_written = false;
    };

    AxisState pitch_, yaw_;
    bool active_ = false;
    bool translated_ = false;
};

}
