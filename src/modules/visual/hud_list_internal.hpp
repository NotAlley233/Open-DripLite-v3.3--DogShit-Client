#pragma once

#include <opendrip/hud_list.h>

#include <vector>

#include "hud_ease.hpp"

namespace opendrip {

inline constexpr uint64_t hud_transition_ms = 250;

inline bool hud_module_listed(const OpenDripHudModule& module, const OpenDripHudListV1& list) {
    const auto category = static_cast<uint32_t>(module.category);
    return module.listed && !(category < 4 && (list.hidden_categories & (1U << category))) &&
           (module.enabled || list.frame_ms - module.transition_ms < hud_transition_ms);
}

struct MeasuredHudModule {
    const OpenDripHudModule* module;
    const char* label;
    const char* suffix;
    const char* key;
    float width;
    float name_width;
    float key_padding;
};

float sort_hud_modules(MeasuredHudModule* first, MeasuredHudModule* last, uint64_t now_ms);

int build_hud_list_rows(const OpenDripHudListV1& list, const OpenDripHudListFontV1& font,
                        OpenDripHudListRow* rows, OpenDripHudListExtent& extent,
                        std::vector<MeasuredHudModule>& measured);

}
