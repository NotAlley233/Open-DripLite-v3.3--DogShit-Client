#include "item_esp_boxes.hpp"

#include <cmath>

namespace opendrip {

DroppedItemBoxStyle dropped_item_box_style(int32_t effect_mode, int32_t box_mode) {
    if (effect_mode != 0 && box_mode != 1) {
        return {1.0f, 0.45f};
    }
    DroppedItemBoxStyle style{2.0f, 1.0f};
    style.composite[0] = {0.25f, 1.0f, 0.75f, box_mode == 1};
    style.composite_count = 1;
    if (effect_mode == 0) {
        style.composite[1] = {1.0f, 0.5f, 0.75f, true};
        style.composite_count = 2;
    }
    return style;
}

DroppedItemBox layout_dropped_item_box(const DroppedItemRecord& record, const DroppedItemBoxView& view,
                                      const std::array<double, 16>& model_view, const DroppedItemBoxStyle& style) {
    DroppedItemBox result{};
    std::array<double, 3> center{}, size{};
    for (std::size_t axis = 0; axis < center.size(); ++axis) {
        const double low = record.bounds_min[axis];
        const double high = record.bounds_max[axis];
        const double position = record.position[axis];
        const double relative_low = low - position;
        const double current = position + relative_low;
        const double previous = relative_low + record.previous_position[axis];
        size[axis] = high - low;
        const double half_extent = size[axis] * 0.5;
        center[axis] = ((current - previous) * view.partial + previous) + half_extent - view.origin[axis];

        const double cull_origin = axis == 1 ? view.origin[axis] - view.eye_offset : view.origin[axis];
        const double relative_min = low - cull_origin;
        const double relative_max = high - cull_origin;
        result.cull[0].minimum[axis] = relative_min - 1.0;
        result.cull[0].maximum[axis] = relative_min + 1.0;
        result.cull[1].minimum[axis] = relative_max - 1.0;
        result.cull[1].maximum[axis] = relative_max + 1.0;
    }
    const float age = record.age + view.partial;
    const float bob = static_cast<float>(std::sin(static_cast<double>(age / 10.0f + record.phase)));
    center[1] = (center[1] + (bob * 0.1f + 0.1f)) + 0.125;
    const double angle = age / 20.0f + record.phase;
    const double cosine = std::cos(angle);
    const double sine = std::sin(angle);
    const double rotation_y = (1.0 - cosine) + cosine;
    const double rotation_xz = 0.0 + sine;
    const double rotation_zx = 0.0 - sine;
    // The matrix stack translates, scales twice, then rotates before the float upload.
    for (std::size_t row = 0; row < 4; ++row) {
        const double x = model_view[row];
        const double y = model_view[4 + row];
        const double z = model_view[8 + row];
        const double scaled_x = (x * size[0]) * 1.5;
        const double scaled_y = (y * size[1]) * 1.5;
        const double scaled_z = (z * size[2]) * 1.5;
        result.model_view[row] = static_cast<float>((scaled_x * cosine + scaled_y * 0.0) + scaled_z * rotation_zx);
        result.model_view[4 + row] = static_cast<float>((scaled_x * 0.0 + scaled_y * rotation_y) + scaled_z * 0.0);
        result.model_view[8 + row] = static_cast<float>((scaled_x * rotation_xz + scaled_y * 0.0) + scaled_z * cosine);
        result.model_view[12 + row] = static_cast<float>(((x * center[0] + y * center[1]) + z * center[2]) +
                                                         model_view[12 + row]);
    }
    result.color = {record.rgb[0] / style.color_divisor, record.rgb[1] / style.color_divisor,
                    record.rgb[2] / style.color_divisor, style.alpha};
    return result;
}

}
