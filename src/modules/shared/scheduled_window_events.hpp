#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace opendrip {

enum class WindowEventOwner { shared, secondary_association };

struct ScheduledWindowEvent {
    uint64_t deadline_millis;
    int32_t virtual_key;
    bool pressed;
    int32_t source = 1;
    WindowEventOwner owner = WindowEventOwner::shared;
};

struct ScheduledWindowMessage {
    uint32_t id;
    uint32_t wparam;
    uint32_t lparam;
    WindowEventOwner owner = WindowEventOwner::shared;
};

struct WindowBindingMessages {
    int virtual_key;
    ScheduledWindowMessage down, up;
    bool sign_extend_lparam;
};

struct ScheduledWindowEventHost {
    void* context;
    bool ready;
    bool interactable;
    int32_t cursor_x;
    int32_t cursor_y;
    uint64_t (*now_millis)(void*);
    void (*send_message)(void*, ScheduledWindowMessage);
    // A due digit is consumed once the host attempts the selection.
    bool (*select_hotbar)(void*, int32_t slot);
    void (*send_key)(void*, int32_t virtual_key, bool pressed) = nullptr;
};

// Shared window queue for mouse buttons, keyboard bindings, and hotbar selection.
class ScheduledWindowEvents {
public:
    bool reserve_additional(std::size_t count) noexcept;
    bool enqueue(ScheduledWindowEvent event) noexcept;
    bool enqueue(const ScheduledWindowEvent* events, std::size_t count) noexcept;
    void dispatch(const ScheduledWindowEventHost& host);
    void cancel(WindowEventOwner owner) noexcept;
    void clear() noexcept { entries_.clear(); }
    bool empty() const noexcept { return entries_.empty(); }

private:
    std::vector<ScheduledWindowEvent> entries_;
};

}
