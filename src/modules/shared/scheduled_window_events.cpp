#include "scheduled_window_events.hpp"

#include <algorithm>
#include <exception>

namespace opendrip {

bool ScheduledWindowEvents::reserve_additional(std::size_t count) noexcept {
    if (count > entries_.max_size() - entries_.size()) {
        return false;
    }
    try {
        entries_.reserve(entries_.size() + count);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool ScheduledWindowEvents::enqueue(ScheduledWindowEvent event) noexcept {
    return enqueue(&event, 1);
}

bool ScheduledWindowEvents::enqueue(const ScheduledWindowEvent* events, std::size_t count) noexcept {
    if (count == 0) {
        return true;
    }
    if (!events || count > entries_.max_size() - entries_.size()) {
        return false;
    }
    try {
        entries_.insert(entries_.end(), events, events + count);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

void ScheduledWindowEvents::cancel(WindowEventOwner owner) noexcept {
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [owner](const auto& event) {
        return event.owner == owner;
    }), entries_.end());
}

void ScheduledWindowEvents::dispatch(const ScheduledWindowEventHost& host) {
    if (!host.ready) {
        clear();
        return;
    }
    std::vector<ScheduledWindowEvent> due;
    due.reserve(entries_.size());
    auto kept = entries_.begin();
    for (const auto& event : entries_) {
        if (host.now_millis(host.context) >= event.deadline_millis) {
            due.push_back(event);
        } else {
            *kept++ = event;
        }
    }
    entries_.erase(kept, entries_.end());

    constexpr int32_t first_hotbar_key = 0x31;
    constexpr int32_t last_hotbar_key = 0x39;
    constexpr int32_t wheel_key = -2;
    constexpr uint32_t mouse_wheel = 0x020a;
    constexpr uint32_t wheel_position = 0x02ea0503;
    const auto cursor = (static_cast<uint32_t>(host.cursor_x) & 0xFFFFu) |
                        (static_cast<uint32_t>(host.cursor_y) << 16u);
    for (const auto& event : due) {
        if (event.virtual_key >= first_hotbar_key && event.virtual_key <= last_hotbar_key) {
            if (host.interactable) {
                host.select_hotbar(host.context, event.virtual_key - first_hotbar_key);
            } else if (event.source <= 2) {
                enqueue({host.now_millis(host.context) + 50, event.virtual_key, true, event.source + 1, event.owner});
            }
        } else if (event.virtual_key == wheel_key) {
            const auto delta = static_cast<uint16_t>(event.pressed ? 120 : -120);
            host.send_message(host.context, {mouse_wheel, static_cast<uint32_t>(delta) << 16u,
                                             wheel_position, event.owner});
        } else {
            uint32_t message = 0;
            uint32_t buttons = 0;
            switch (event.virtual_key) {
            case 1: message = 0x0201; buttons = 1; break;
            case 2: message = 0x0204; buttons = 2; break;
            case 4: message = 0x0207; buttons = 0x10; break;
            default: break;
            }
            if (message) {
                host.send_message(host.context, {message + !event.pressed, buttons, cursor, event.owner});
            } else if (host.send_key) {
                host.send_key(host.context, event.virtual_key, event.pressed);
            }
        }
    }
}

}
