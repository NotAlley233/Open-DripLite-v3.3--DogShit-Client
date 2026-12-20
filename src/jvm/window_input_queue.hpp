#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <array>
#include <cstddef>
#include <mutex>

namespace opendrip {

enum class WindowInputHandler : unsigned char {
    trail,
    item,
    view,
    panel,
};

struct WindowInputMessage {
    WindowInputHandler handler = WindowInputHandler::trail;
    HWND window = nullptr;
    UINT message = 0;
    WPARAM wparam = 0;
    LPARAM lparam = 0;
};

// Window subclasses run on the window thread while frame/control work owns
// runtime_mutex. Queueing the raw message keeps high-rate input from being
// silently dropped when try_lock fails; the frame thread replays it in order.
class WindowInputQueue {
public:
    static constexpr std::size_t capacity = 512;

    bool push(const WindowInputMessage& message) noexcept {
        const std::lock_guard lock(mutex_);
        if (count_ == capacity) {
            return false;
        }
        ring_[tail_] = message;
        tail_ = (tail_ + 1) % capacity;
        ++count_;
        return true;
    }

    bool pop(WindowInputMessage& message) noexcept {
        const std::lock_guard lock(mutex_);
        if (!count_) {
            return false;
        }
        message = ring_[head_];
        head_ = (head_ + 1) % capacity;
        --count_;
        return true;
    }

    std::size_t size() const noexcept {
        const std::lock_guard lock(mutex_);
        return count_;
    }

    void clear() noexcept {
        const std::lock_guard lock(mutex_);
        head_ = tail_ = count_ = 0;
    }

private:
    mutable std::mutex mutex_;
    std::array<WindowInputMessage, capacity> ring_{};
    std::size_t head_ = 0, tail_ = 0, count_ = 0;
};

} // namespace opendrip
