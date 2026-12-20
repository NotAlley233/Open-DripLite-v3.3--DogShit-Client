#pragma once

#include <opendrip/hud.h>

#include <array>
#include <vector>

namespace opendrip {

class RectangleBatch {
public:
    void add(const OpenDripHudRow& row, float viewport_width, float viewport_height,
             const OpenDripHudColor& fill = {1, 1, 1, 1}, const OpenDripHudColor& outline = {1, 1, 1, 1},
             float outline_width = 0.0f);
    // The shader reads bottom-right, top-right, bottom-left and top-left in that order.
    void add(float x, float y, float width, float height, float viewport_width, float viewport_height,
             const std::array<float, 4>& corner_radii, const OpenDripHudColor& fill,
             const OpenDripHudColor& outline, float outline_width);
    void add_unclipped(const OpenDripHudRow& row, const OpenDripHudColor& fill = {1, 1, 1, 1},
                       const OpenDripHudColor& outline = {1, 1, 1, 1}, float outline_width = 0.0f);
    bool submit(const OpenDripHudMaskTargetV1& target, const double* model_view, size_t max_instances = 0) const;

private:
    void append(float x, float y, float width, float height, const std::array<float, 4>& corner_radii,
                const OpenDripHudColor& fill, const OpenDripHudColor& outline, float outline_width);
    static constexpr size_t floats_per_instance = 31;
    std::vector<float> instances_;
};

}
