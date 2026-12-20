#include "rectangles.hpp"

#include <algorithm>
#include <array>

namespace opendrip {

namespace {

std::array<float, 4> radii(const OpenDripHudRow& row) {
    const float radius = row.all_corners ? row.radius : 0.0f;
    return {radius, radius, row.radius, radius};
}

}

void RectangleBatch::add(const OpenDripHudRow& row, float viewport_width, float viewport_height,
                         const OpenDripHudColor& fill, const OpenDripHudColor& outline, float outline_width) {
    add(row.x, row.y, row.width, row.height, viewport_width, viewport_height,
        radii(row), fill, outline, outline_width);
}

void RectangleBatch::add(float x, float y, float width, float height, float viewport_width, float viewport_height,
                         const std::array<float, 4>& corner_radii, const OpenDripHudColor& fill,
                         const OpenDripHudColor& outline, float outline_width) {
    if (x + width < 0 || y + height < 0 || y > viewport_height || x > viewport_width) {
        return;
    }
    append(x, y, width, height, corner_radii, fill, outline, outline_width);
}

void RectangleBatch::add_unclipped(const OpenDripHudRow& row, const OpenDripHudColor& fill,
                                   const OpenDripHudColor& outline, float outline_width) {
    append(row.x, row.y, row.width, row.height, radii(row), fill, outline, outline_width);
}

void RectangleBatch::append(float x, float y, float width, float height, const std::array<float, 4>& corner_radii,
                            const OpenDripHudColor& fill, const OpenDripHudColor& outline, float outline_width) {
    const float half_width = width * 0.5f;
    const float half_height = height * 0.5f;
    const float center_x = half_width + x;
    const float center_y = half_height + y;
    // The sample forms its columns through matrix arithmetic. The zero
    // products matter for unordered inputs and signed zero.
    const float width_zero = width * 0.0f;
    const float height_zero = height * 0.0f;
    const float x_zero = center_x * 0.0f;
    const float y_zero = center_y * 0.0f;
    const float z = 0.0f + (y_zero + x_zero);
    const std::array<float, floats_per_instance> record{
        width, width_zero, width_zero, width_zero,
        height_zero, height, height_zero, height_zero,
        0.0f, 0.0f, 0.0f, 0.0f,
        (y_zero + center_x) + 0.0f, (x_zero + center_y) + 0.0f, z, 1.0f + z,
        half_width, half_height,
        corner_radii[0] * 0.5f, corner_radii[1] * 0.5f, corner_radii[2] * 0.5f, corner_radii[3] * 0.5f,
        fill.red, fill.green, fill.blue, fill.alpha,
        outline.red, outline.green, outline.blue, outline.alpha,
        outline_width,
    };
    instances_.insert(instances_.end(), record.begin(), record.end());
}

bool RectangleBatch::submit(const OpenDripHudMaskTargetV1& target, const double* model_view,
                            size_t max_instances) const {
    if (instances_.empty()) {
        return true;
    }
    constexpr uint32_t array_buffer = 0x8892;
    constexpr uint32_t triangle_strip = 5;
    constexpr uint32_t unsigned_short = 0x1403;
    const size_t total = instances_.size() / floats_per_instance;
    const size_t limit = max_instances ? max_instances : total;
    for (size_t offset = 0; offset < total;) {
        const size_t count = std::min(total - offset, limit);
        const OpenDripHudRectangles batch{
            instances_.data() + offset * floats_per_instance, count * floats_per_instance * sizeof(float),
            count, model_view, array_buffer, triangle_strip, 4, unsigned_short,
        };
        if (!target.submit_rectangles(target.context, &batch)) {
            return false;
        }
        offset += count;
    }
    return true;
}

}
