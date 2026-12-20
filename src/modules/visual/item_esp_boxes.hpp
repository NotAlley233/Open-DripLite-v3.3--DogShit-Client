#pragma once

#include "item_esp.hpp"

#include <array>
#include <cstddef>

namespace opendrip {

struct DroppedItemBoxPass {
    float alpha, alpha_scale, outline_width;
    bool outline_only;
};

struct DroppedItemBoxStyle {
    float color_divisor, alpha;
    std::array<DroppedItemBoxPass, 2> composite{};
    std::size_t composite_count = 0;
};

struct DroppedItemFrustumBox {
    std::array<double, 3> minimum, maximum;
};

struct DroppedItemBoxView {
    std::array<double, 3> origin;
    float eye_offset;
    float partial;
};

struct DroppedItemBox {
    std::array<float, 16> model_view;
    std::array<float, 4> color;
    std::array<DroppedItemFrustumBox, 2> cull;
};

DroppedItemBoxStyle dropped_item_box_style(int32_t effect_mode, int32_t box_mode);
DroppedItemBox layout_dropped_item_box(const DroppedItemRecord& record, const DroppedItemBoxView& view,
                                      const std::array<double, 16>& model_view, const DroppedItemBoxStyle& style);

}
