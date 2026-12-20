#include "chat_panel_outbox.hpp"

#include <algorithm>
#include <cstring>
#include <new>
#include <utility>

namespace opendrip {
namespace {

constexpr std::size_t payload_offset = 8;
constexpr std::size_t submission_text_size = 256;
constexpr uint32_t submission_payload_size = sizeof(uint32_t) + submission_text_size;

}

void HudPanelOutboundEvent::copy_slot(uint8_t* destination) const noexcept {
    std::memcpy(destination, bytes_.data(), bytes_.size());
}

std::size_t HudPanelOutbox::next_write() const noexcept {
    return (write_ + 1) % slots_.size();
}

bool HudPanelOutbox::full() const noexcept {
    return next_write() == read_;
}

void HudPanelOutbox::push(HudPanelSlotTag tag, uint32_t sequence, std::string text) noexcept {
    auto& slot = slots_[write_];
    slot.tag = tag;
    slot.sequence = sequence;
    slot.text = std::move(text);

    auto& bytes = slot.bytes_;
    auto* payload = bytes.data() + payload_offset;
    auto* text_bytes = payload;
    const auto text_size = slot.text.size() + 1;
    uint32_t length = static_cast<uint32_t>(text_size);
    if (tag == HudPanelSlotTag::submission) {
        length = submission_payload_size;
        std::memcpy(payload, &sequence, sizeof(sequence));
        text_bytes += sizeof(sequence);
    }
    bytes[0] = static_cast<uint8_t>(tag);
    std::memcpy(bytes.data() + 4, &length, sizeof(length));
    std::memcpy(text_bytes, slot.text.c_str(), text_size);
    // Native producers overwrite only their declared payload when a slot is reused.
    std::fill(text_bytes + text_size, native_mode ? payload + length : bytes.data() + bytes.size(), 0);
    write_ = next_write();
}

void HudPanelOutbox::submit(std::string_view text) {
    if (!full()) {
        push(HudPanelSlotTag::submission, sequence_ + 1, std::string(text.substr(0, submission_text_size - 1)));
    }
    ++sequence_;
}

void HudPanelOutbox::publish_roster(std::string_view name, bool member) noexcept {
    if (!native_mode || full() || name.size() >= hud_panel_slot_size - payload_offset) {
        return;
    }
    try {
        push(member ? HudPanelSlotTag::roster_add : HudPanelSlotTag::roster_remove, 0, std::string(name));
    } catch (const std::bad_alloc&) {
        // Membership remains local when its event cannot be stored.
    }
}

const HudPanelOutboundEvent* HudPanelOutbox::front() const noexcept {
    return read_ == write_ ? nullptr : &slots_[read_];
}

void HudPanelOutbox::pop() noexcept {
    if (read_ != write_) {
        slots_[read_].text.clear();
        read_ = (read_ + 1) % slots_.size();
    }
}

}
