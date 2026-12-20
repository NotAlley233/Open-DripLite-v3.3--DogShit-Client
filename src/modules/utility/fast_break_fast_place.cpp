#include "fast_break_fast_place.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace opendrip {
namespace {

struct PlaceItemIds {
    std::int32_t through_version;
    std::int32_t experience_bottle;
    std::int32_t snowball;
    std::int32_t egg;
};

constexpr PlaceItemIds place_item_ids[] = {
    {28, 0x180, 0x14c, 0x158},
    {31, 0x2f4, 0x259, 0x26c},
    {36, 0x337, 0x29a, 0x2aa},
    {40, 0x3ac, 0x30c, 0x31a},
    {43, 0x3d7, 0x331, 0x340},
    {44, 0x3f8, 0x34d, 0x35c},
    {45, 0x410, 0x364, 0x373},
    {47, 0x414, 0x368, 0x377},
    {49, 0x43b, 0x38d, 0x39c},
    {51, 0x440, 0x390, 0x39f},
    {53, 0x469, 0x3a8, 0x3b7},
    {std::numeric_limits<std::int32_t>::max(), 0x472, 0x3b1, 0x3c0},
};

bool qualifies_for_fast_place(const FastPlaceItem& item, const PlaceItemIds& ids) noexcept {
    return item.is_block || item.item_id == ids.experience_bottle ||
           item.item_id == ids.snowball || item.item_id == ids.egg;
}

void stage1_fast_place(bool ready, bool module39_active, std::int32_t host_version,
                       const FastPlaceSettings& settings, const InteractionDelayHost& host) {
    if (!ready || module39_active || host.read_item_use_ticks() > 0) {
        return;
    }

    const auto& ids = *std::find_if(std::begin(place_item_ids), std::end(place_item_ids),
                                   [host_version](const auto& row) { return host_version <= row.through_version; });
    if ((qualifies_for_fast_place(host.read_place_item(true), ids) ||
         qualifies_for_fast_place(host.read_place_item(false), ids)) &&
        host.read_use_delay() > settings.use_delay) {
        host.write_use_delay(settings.use_delay);
    }
}

}

void InteractionDelayState::stage1_fast_break(bool ready, const FastBreakSettings& settings,
                                               const InteractionDelayHost& host) {
    if (!ready) {
        previous_break_progress_ = 0.0f;
        return;
    }

    if (settings.hit_delay != 5 && host.read_break_delay() > settings.hit_delay) {
        host.write_break_delay(settings.hit_delay);
    }

    const float progress = host.read_break_progress();
    const float delta = progress - previous_break_progress_;
    previous_break_progress_ = progress;
    // The ordered range checks leave NaN eligible for the remaining gates.
    if (std::islessequal(progress, 0.0f) || std::isgreaterequal(progress, 1.0f) ||
        (settings.require_tool && !host.holds_break_tool()) ||
        (settings.ignore_beds && host.targets_bed())) {
        return;
    }

    if (settings.instant) {
        host.write_break_progress(1.0f);
        return;
    }

    // Keep the original single-precision operations and their rounding.
    const float base = progress - delta;
    // MULSS keeps the destination NaN when both operands are NaN.
    const float adjustment = std::isnan(delta) ? delta : delta * settings.damage_multiplier;
    host.write_break_progress(adjustment + base);
}

void InteractionDelayState::stage1(bool ready, bool module39_active, std::int32_t host_version,
                                   const FastBreakSettings* fast_break, const FastPlaceSettings* fast_place,
                                   const InteractionDelayHost& host) {
    if (fast_break) {
        stage1_fast_break(ready, *fast_break, host);
    }
    if (fast_place) {
        stage1_fast_place(ready, module39_active, host_version, *fast_place, host);
    }
}

}
