#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "chat_panel_records.hpp"
#include "chat_panel_slot.hpp"

namespace opendrip {

struct HudPanelInboxSlot {
    static constexpr size_t size = hud_panel_slot_size;
    std::array<uint8_t, size> bytes;

    HudPanelSlotTag tag() const noexcept { return static_cast<HudPanelSlotTag>(bytes[0]); }
    HudPanelRecord record() const;
    uint8_t border_state() const noexcept { return bytes[8]; }
    int32_t count() const noexcept;
};

class HudPanelInbox {
public:
    int enqueue(const uint8_t* bytes, size_t size) noexcept;
    const HudPanelInboxSlot* front() const noexcept;
    void pop() noexcept;

    bool ready = false;

private:
    std::array<HudPanelInboxSlot, hud_panel_slot_count> slots_;
    size_t read_ = 0;
    size_t write_ = 0;
};

}
