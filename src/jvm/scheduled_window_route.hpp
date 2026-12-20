#pragma once

#include "../modules/shared/scheduled_window_events.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <array>
#include <bitset>
#include <optional>

namespace opendrip {

inline bool post_mouse_button(HWND window, bool right, bool pressed) noexcept {
    DWORD process = 0;
    if (!window || !GetWindowThreadProcessId(window, &process) || process != GetCurrentProcessId()) {
        return false;
    }
    POINT cursor{};
    GetCursorPos(&cursor);
    const auto packed = static_cast<uint32_t>(MAKELONG(static_cast<WORD>(cursor.x), static_cast<WORD>(cursor.y)));
    const auto message = (right ? WM_RBUTTONDOWN : WM_LBUTTONDOWN) + (pressed ? 0 : 1);
    PostMessageA(window, message, right ? VK_RBUTTON : VK_LBUTTON, static_cast<LPARAM>(packed));
    return true;
}

inline bool post_right_button(HWND window, bool pressed) noexcept {
    return post_mouse_button(window, true, pressed);
}

class ScheduledWindowRoute {
public:
    void capture(HWND window) noexcept {
        if (window_ != window) {
            release_right_button();
            release_secondary_association();
            clear_jump();
            clear_sneak(true);
            dispatch_movement_filters(false);
            modal_filters_.fill(0);
            window_ = window;
            procedure_ = nullptr;
        }
        if (!procedure_ && owned_by_current_thread()) {
            procedure_ = reinterpret_cast<WNDPROC>(GetWindowLongPtrA(window_, GWLP_WNDPROC));
        }
    }

    HWND window() const noexcept { return window_; }
    bool available() const noexcept { return procedure_ && owned_by_current_thread(); }

    void send(ScheduledWindowMessage message) noexcept {
        if (available()) {
            CallWindowProcA(procedure_, window_, message.id, message.wparam, message.lparam);
            if (message.id == WM_RBUTTONDOWN || message.id == WM_RBUTTONUP) {
                right_down_ = message.id == WM_RBUTTONDOWN;
            }
            if (message.owner == WindowEventOwner::secondary_association && message.id == WM_LBUTTONUP) {
                secondary_down_ = false;
            }
        }
    }

    void press_secondary_association() noexcept {
        if (available()) {
            POINT cursor{};
            GetCursorPos(&cursor);
            const auto packed = MAKELONG(static_cast<WORD>(cursor.x), static_cast<WORD>(cursor.y));
            CallWindowProcA(procedure_, window_, WM_LBUTTONDOWN, VK_LBUTTON, static_cast<LPARAM>(packed));
            secondary_down_ = true;
        }
    }

    void release_secondary_association() noexcept {
        if (!secondary_down_) {
            return;
        }
        if (available()) {
            POINT cursor{};
            GetCursorPos(&cursor);
            const auto packed = static_cast<uint32_t>(MAKELONG(static_cast<WORD>(cursor.x), static_cast<WORD>(cursor.y)));
            send({WM_LBUTTONUP, VK_LBUTTON, packed, WindowEventOwner::secondary_association});
        } else {
            post_mouse_button(window_, false, false);
        }
        secondary_down_ = false;
    }

    void release_right_button() noexcept {
        if (right_down_) {
            POINT cursor{};
            GetCursorPos(&cursor);
            const auto packed = static_cast<uint32_t>(MAKELONG(static_cast<WORD>(cursor.x), static_cast<WORD>(cursor.y)));
            send({WM_RBUTTONUP, VK_RBUTTON, packed});
            right_down_ = false;
        }
    }

    void press_jump(const WindowBindingMessages& key) noexcept {
        if (!available()) {
            return;
        }
        release_jump();
        send_keyboard(key, true, jump_filter_);
        jump_ = key;
    }

    void release_jump() noexcept {
        if (jump_ && available()) {
            send_keyboard(*jump_, false, jump_filter_);
            jump_.reset();
        }
    }

    void clear_jump() noexcept {
        release_jump();
        jump_.reset();
        jump_filter_.reset();
    }

    bool set_sneak(const WindowBindingMessages& key, bool pressed) noexcept {
        if (!available()) {
            return false;
        }
        if (sneak_ && sneak_->virtual_key != key.virtual_key) {
            send_keyboard(*sneak_, false, sneak_filter_);
        }
        send_keyboard(key, pressed, sneak_filter_);
        sneak_ = pressed ? std::optional(key) : std::nullopt;
        return true;
    }

    bool clear_sneak(bool release_pressed) noexcept {
        const bool released = release_pressed && sneak_ && available();
        if (released) {
            send_keyboard(*sneak_, false, sneak_filter_);
        }
        sneak_.reset();
        sneak_filter_.reset();
        return released;
    }

    void send_binding(const WindowBindingMessages& key, bool pressed) noexcept {
        if (available()) {
            const auto message = pressed ? key.down : key.up;
            const auto payload = key.sign_extend_lparam ? static_cast<LPARAM>(static_cast<int32_t>(message.lparam))
                                                      : static_cast<LPARAM>(message.lparam);
            CallWindowProcA(procedure_, window_, message.id, message.wparam, payload);
        }
    }

    void click_container_slot(int32_t x, int32_t y) noexcept {
        if (available()) {
            const auto packed = static_cast<uint32_t>(MAKELONG(static_cast<WORD>(x), static_cast<WORD>(y)));
            const auto payload = static_cast<LPARAM>(static_cast<int32_t>(packed));
            CallWindowProcA(procedure_, window_, WM_MOUSEMOVE, 1, payload);
            CallWindowProcA(procedure_, window_, WM_LBUTTONDOWN, 1, payload);
            CallWindowProcA(procedure_, window_, WM_LBUTTONUP, 1, payload);
        }
    }

    void queue_movement_filter(int32_t key, bool suppress_repeat) noexcept {
        if (key > 0) {
            const auto slot = static_cast<unsigned int>(key) % movement_filter_.size();
            movement_changes_.set(slot);
            pending_movement_filter_.set(slot, suppress_repeat);
        }
    }

    bool needs_movement_filter_service() const noexcept {
        return movement_filter_.any() || movement_changes_.any();
    }

    void dispatch_movement_filters(bool ready) noexcept {
        if (ready) {
            jump_filter_ &= ~movement_changes_;
            sneak_filter_ &= ~movement_changes_;
            movement_filter_ = (movement_filter_ & ~movement_changes_) | pending_movement_filter_;
            for (std::size_t index = 0; index < modal_filters_.size(); ++index) {
                if (movement_changes_.test(index)) {
                    modal_filters_[index] = 0;
                }
            }
        } else {
            movement_filter_.reset();
        }
        pending_movement_filter_.reset();
        movement_changes_.reset();
    }

    bool suppress_key_repeat(int32_t key) const noexcept {
        const auto slot = static_cast<unsigned int>(key) % jump_filter_.size();
        return key > 0 && (jump_filter_.test(slot) || sneak_filter_.test(slot) || movement_filter_.test(slot));
    }

    void set_modal_filter(int32_t slot, int32_t value) noexcept {
        if (slot < 0 || static_cast<std::size_t>(slot) >= modal_filters_.size()) {
            return;
        }
        const auto index = static_cast<std::size_t>(slot);
        modal_filters_[index] = value == 3 || value == 4 ? static_cast<int8_t>(value) : 0;
        jump_filter_.reset(index);
        sneak_filter_.reset(index);
        movement_filter_.reset(index);
    }

    int32_t modal_filter(int32_t key) const noexcept {
        const auto value = key >= 0 ? modal_filters_[static_cast<unsigned int>(key) % modal_filters_.size()] : 0;
        return value ? value : -1;
    }

    bool suppress_modal_message(UINT message, int32_t key) const noexcept {
        if (message == WM_MOUSEMOVE) {
            const auto value = modal_filter(VK_LBUTTON);
            return value == 3 || value == 4;
        }
        const bool keyboard = message == WM_KEYDOWN || message == WM_KEYUP ||
                              message == WM_SYSKEYDOWN || message == WM_SYSKEYUP;
        const bool right_button = message >= WM_RBUTTONDOWN && message <= WM_RBUTTONDBLCLK;
        return (keyboard || right_button) && modal_filter(key) == 4;
    }

private:
    void send_keyboard(const WindowBindingMessages& key, bool pressed, std::bitset<128>& filter) noexcept {
        send_binding(key, pressed);
        const auto slot = static_cast<unsigned int>(key.virtual_key) % filter.size();
        jump_filter_.reset(slot);
        sneak_filter_.reset(slot);
        movement_filter_.reset(slot);
        modal_filters_[slot] = 0;
        filter.set(slot, !pressed);
    }

    bool owned_by_current_thread() const noexcept {
        DWORD process = 0;
        return window_ && GetWindowThreadProcessId(window_, &process) == GetCurrentThreadId() &&
               process == GetCurrentProcessId();
    }

    HWND window_ = nullptr;
    WNDPROC procedure_ = nullptr;
    bool right_down_ = false;
    bool secondary_down_ = false;
    std::optional<WindowBindingMessages> jump_, sneak_;
    std::bitset<128> jump_filter_;
    std::bitset<128> sneak_filter_;
    std::bitset<128> movement_filter_, movement_changes_, pending_movement_filter_;
    std::array<int8_t, 128> modal_filters_{};
};

}
