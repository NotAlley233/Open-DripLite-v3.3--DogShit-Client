#include <opendrip/hud_list.h>

#include <cmath>
#include <new>
#include <stdexcept>
#include <vector>

#include "hud_list_internal.hpp"

namespace opendrip {

namespace {

float quantize(float value, float step) {
    const float remainder = std::fmod(value, step);
    return remainder == 0.0f ? value : (value - remainder) + step;
}

void make_row(const MeasuredHudModule& entry, const MeasuredHudModule* next,
              const OpenDripHudListV1& list, const OpenDripHudListFontV1& font, float size,
              float y, OpenDripHudListRow& row) {
    const float line = font.line_height(font.context, size);
    const float detail_line = font.line_height(font.context, size - 1.0f);
    const float base_width = quantize(entry.width + 6.0f, 2.0f);
    const float base_height = quantize(line, 1.0f) + (list.rounded ? 5.0f : 0.0f);
    float left = list.anchor_x - base_width;
    float height = base_height;
    const uint64_t elapsed = list.frame_ms - entry.module->transition_ms;
    if (elapsed < hud_transition_ms) {
        const float eased = hud_ease(elapsed, hud_transition_ms);
        if (entry.module->enabled) {
            left = list.anchor_x - (base_width * eased);
            height = eased * base_height;
        } else {
            left += base_width * eased;
            height = base_height - (eased * base_height);
        }
    }
    float radius = 0.0f;
    if (list.rounded) {
        radius = base_height / 3.0f;
        if (next && next->width != -1.0f) {
            const float delta = quantize(entry.width, 2.0f) - quantize(next->width, 2.0f);
            const float limit = delta + delta;
            radius = radius < limit ? radius : limit;
        }
    }

    row = {};
    row.mask = {left - 3.0f, y, (list.anchor_x - left) + 3.0f, height, radius, 0, 0, 0};
    row.module_id = entry.module->id;
    const float content_height = base_height - 1.0f;
    const auto name_color = entry.module->name_argb ? entry.module->name_argb : list.default_name_argb;
    const auto detail_color = entry.module->detail_argb ? entry.module->detail_argb : 0xff999999U;
    row.text[row.text_count++] = {entry.label, 6.0f, (content_height - line) * 0.5f, size, name_color};
    const float detail_y = (content_height - detail_line) * 0.5f;
    const float text_end = entry.name_width + 6.0f;
    if (entry.key) {
        row.text[row.text_count++] = {entry.key, text_end + 3.0f, detail_y, size - 1.0f, detail_color};
    }
    if (entry.suffix) {
        row.text[row.text_count++] = {entry.suffix, (text_end + entry.key_padding) + 3.0f,
                                     detail_y, size - 1.0f, detail_color};
    }
}

}

int build_hud_list_rows(const OpenDripHudListV1& list, const OpenDripHudListFontV1& font,
                        OpenDripHudListRow* rows, OpenDripHudListExtent& extent,
                        std::vector<MeasuredHudModule>& measured) {
    const float size = list.font_scale * 10.0f;
    // 0x8a5cf..0x8a611 rewinds the end of the measured range before refilling it.
    measured.clear();
    for (size_t index = 0; index < list.module_count; ++index) {
        const auto& module = list.modules[index];
        if (!hud_module_listed(module, list)) {
            continue;
        }
        const char* name = list.alternate && module.alternate_name ? module.alternate_name : module.name;
        if (!name) {
            return OPENDRIP_INVALID_ARGUMENT;
        }
        const char* suffix = list.show_suffix ? module.suffix : nullptr;
        const char* key = list.show_keys ? module.key : nullptr;
        const float name_width = font.width(font.context, name, size);
        const float suffix_padding = suffix ? font.width(font.context, suffix, size - 1.0f) + 2.0f : 0.0f;
        const float key_padding = key ? font.width(font.context, key, size - 1.0f) + 2.0f : 0.0f;
        const float width = (name_width + key_padding) + suffix_padding;
        if (!std::isfinite(width)) {
            return OPENDRIP_HOST_FAILURE;
        }
        measured.push_back({&module, name, suffix, key, width, name_width, key_padding});
    }
    extent = {};
    if (measured.empty()) {
        return OPENDRIP_OK;
    }
    extent.compared_width = sort_hud_modules(measured.data(), measured.data() + measured.size(), list.frame_ms);
    for (size_t index = 0; index < measured.size(); ++index) {
        const auto* next = index + 1 < measured.size() ? &measured[index + 1] : nullptr;
        const float y = index == 0 ? 0.0f : extent.height - 1.0f;
        make_row(measured[index], next, list, font, size, y, rows[index]);
        extent.height = y + rows[index].mask.height;
    }
    extent.row_count = measured.size();
    return OPENDRIP_OK;
}

}

int opendrip_build_hud_list(const OpenDripHudListV1* list, const OpenDripHudListFontV1* font,
                           OpenDripHudListRow* rows, size_t capacity, OpenDripHudListExtent* extent) {
    if (!list || !font || !extent || list->size != sizeof(*list) || font->size != sizeof(*font) ||
        !font->width || !font->line_height || capacity < list->module_count ||
        (list->module_count != 0 && (!rows || !list->modules))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    try {
        std::vector<opendrip::MeasuredHudModule> measured;
        return opendrip::build_hud_list_rows(*list, *font, rows, *extent, measured);
    } catch (const std::bad_alloc&) {
        return OPENDRIP_HOST_FAILURE;
    } catch (const std::length_error&) {
        return OPENDRIP_HOST_FAILURE;
    }
}
