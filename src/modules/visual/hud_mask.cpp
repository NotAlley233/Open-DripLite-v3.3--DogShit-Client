#include <opendrip/hud.h>

#include <new>
#include <stdexcept>

#include "../../render/rectangles.hpp"

int opendrip_draw_hud_mask(const OpenDripHudMaskV1* mask, const OpenDripHudMaskTargetV1* target) {
    if (!mask || !target || mask->size != sizeof(*mask) || target->size != sizeof(*target) ||
        (mask->row_count && !mask->rows) || !target->enable_blend || !target->blend_function ||
        !target->submit_rectangles) {
        return OPENDRIP_INVALID_ARGUMENT;
    }

    opendrip::RectangleBatch rectangles;
    try {
        for (size_t index = 0; index < mask->row_count; ++index) {
            const OpenDripHudRow& row = mask->rows[index];
            if (!row.post_color && (mask->variant || row.ordinary_mask)) {
                rectangles.add(row, mask->viewport_width, mask->viewport_height);
            }
        }
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }

    if (!target->enable_blend(target->context)) {
        return OPENDRIP_HOST_FAILURE;
    }
    constexpr uint32_t one = 1;
    constexpr uint32_t one_minus_src_alpha = 0x303;
    const bool submitted = target->blend_function(target->context, one, one) &&
                           rectangles.submit(*target, mask->model_view);
    const bool restored = target->blend_function(target->context, one, one_minus_src_alpha) != 0;
    return submitted && restored ? OPENDRIP_OK : OPENDRIP_HOST_FAILURE;
}

int opendrip_draw_hud_post_colors(const OpenDripHudMaskV1* mask, const OpenDripHudColor* colors,
                                 const OpenDripHudMaskTargetV1* target) {
    if (!mask || !target || mask->size != sizeof(*mask) || target->size != sizeof(*target) ||
        (mask->row_count && (!mask->rows || !colors)) || !target->submit_rectangles) {
        return OPENDRIP_INVALID_ARGUMENT;
    }

    opendrip::RectangleBatch rectangles;
    try {
        for (size_t index = 0; index < mask->row_count; ++index) {
            const auto& row = mask->rows[index];
            if (row.post_color) {
                rectangles.add(row, mask->viewport_width, mask->viewport_height, colors[index], colors[index]);
            }
        }
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
    return rectangles.submit(*target, mask->model_view) ? OPENDRIP_OK : OPENDRIP_HOST_FAILURE;
}
