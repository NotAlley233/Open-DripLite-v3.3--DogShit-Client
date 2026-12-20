#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>

namespace opendrip {

class PanelWindow {
public:
    using OnMessage = bool (*)(HWND, UINT, WPARAM, LPARAM) noexcept;

    // Keep this instance alive until the owning thread detaches or destroys the window.
    explicit PanelWindow(OnMessage on_message) noexcept;

    bool attach(HWND window);
    bool detach();
    HWND window() const noexcept;

private:
    static LRESULT CALLBACK dispatch(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                     UINT_PTR id, DWORD_PTR reference) noexcept;

    bool owns_subclass(HWND window) const noexcept;
    void clear(HWND window) noexcept;

    static_assert(std::atomic<HWND>::is_always_lock_free);
    std::atomic<HWND> window_{nullptr};
    std::atomic_flag updating_ = ATOMIC_FLAG_INIT;
    DWORD owner_thread_ = 0;
    OnMessage const on_message_;
};

}
