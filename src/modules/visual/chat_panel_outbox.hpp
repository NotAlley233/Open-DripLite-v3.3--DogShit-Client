#pragma once

#include "chat_panel_slot.hpp"

#include <array>
#include <string>
#include <string_view>

namespace opendrip {

struct HudPanelOutboundEvent {
    HudPanelSlotTag tag;
    uint32_t sequence;
    std::string text;

    void copy_slot(uint8_t* destination) const noexcept;

private:
    friend class HudPanelOutbox;

    std::array<uint8_t, hud_panel_slot_size> bytes_{};
};

class HudPanelOutbox {
public:
    void submit(std::string_view text);
    void publish_roster(std::string_view name, bool member) noexcept;
    const HudPanelOutboundEvent* front() const noexcept;
    void pop() noexcept;
    bool full() const noexcept;

    bool native_mode = false;

private:
    void push(HudPanelSlotTag tag, uint32_t sequence, std::string text) noexcept;
    std::size_t next_write() const noexcept;

    std::array<HudPanelOutboundEvent, hud_panel_slot_count> slots_{};
    std::size_t read_ = 0;
    std::size_t write_ = 0;
    uint32_t sequence_ = 0;
};

}
