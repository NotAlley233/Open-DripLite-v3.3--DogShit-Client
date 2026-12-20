#pragma once

#include <cstddef>
#include <cstdint>

namespace opendrip {

constexpr std::size_t hud_panel_slot_size = 0x408;
constexpr std::size_t hud_panel_slot_count = 64;

enum class HudPanelSlotTag : uint8_t {
    roster_add = 1, roster_remove = 2, record = 3, submission = 4, clear = 5, border = 6, count = 7,
};

}
