#include "chat_panel_inbox.hpp"

#include <opendrip/client.h>

#include <cstring>

namespace opendrip {
namespace {

constexpr size_t title_offset = 0x15;
constexpr size_t body_offset = 0x35;

}

HudPanelRecord HudPanelInboxSlot::record() const {
    uint32_t argb;
    std::memcpy(&argb, bytes.data() + 0x10, sizeof(argb));
    const auto* text = reinterpret_cast<const char*>(bytes.data());
    return {count(), argb, bytes[0x0c], bytes[0x14], text + title_offset, text + body_offset};
}

int32_t HudPanelInboxSlot::count() const noexcept {
    int32_t value;
    std::memcpy(&value, bytes.data() + 8, sizeof(value));
    return value;
}

int HudPanelInbox::enqueue(const uint8_t* bytes, size_t size) noexcept {
    if (!bytes || size != HudPanelInboxSlot::size) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    const auto next = (write_ + 1) % slots_.size();
    if (next == read_) {
        return OPENDRIP_BUSY;
    }
    auto& slot = slots_[write_];
    std::memcpy(slot.bytes.data(), bytes, size);
    const auto* copied = slot.bytes.data();
    if (slot.tag() == HudPanelSlotTag::record &&
        (!std::memchr(copied + title_offset, 0, body_offset - title_offset) ||
         !std::memchr(copied + body_offset, 0, size - body_offset))) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    write_ = next;
    return OPENDRIP_OK;
}

const HudPanelInboxSlot* HudPanelInbox::front() const noexcept {
    return read_ == write_ ? nullptr : &slots_[read_];
}

void HudPanelInbox::pop() noexcept {
    read_ = (read_ + 1) % slots_.size();
}

}
