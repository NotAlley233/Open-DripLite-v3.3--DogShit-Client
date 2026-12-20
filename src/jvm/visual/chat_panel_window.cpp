#include "chat_panel_window.hpp"

#include <commctrl.h>
#include <cstring>

namespace opendrip {

namespace {

DWORD window_thread(HWND window) noexcept {
    DWORD process = 0;
    const DWORD thread = GetWindowThreadProcessId(window, &process);
    return process == GetCurrentProcessId() ? thread : 0;
}

class TryUpdate {
public:
    explicit TryUpdate(std::atomic_flag& updating) noexcept : updating_(updating), acquired_(!updating.test_and_set()) {}
    ~TryUpdate() { if (acquired_) updating_.clear(); }

    TryUpdate(const TryUpdate&) = delete;
    TryUpdate& operator=(const TryUpdate&) = delete;

    explicit operator bool() const noexcept { return acquired_; }

private:
    std::atomic_flag& updating_;
    bool acquired_;
};

template<class Function>
Function subclass_function(HMODULE library, const char* name, WORD ordinal) noexcept {
    auto address = GetProcAddress(library, name);
    if (!address) {
        address = GetProcAddress(library, MAKEINTRESOURCEA(ordinal));
    }
    Function function;
    static_assert(sizeof(function) == sizeof(address));
    std::memcpy(&function, &address, sizeof(function));
    return function;
}

struct SubclassApi {
    decltype(&SetWindowSubclass) set = nullptr;
    decltype(&GetWindowSubclass) get = nullptr;
    decltype(&RemoveWindowSubclass) remove = nullptr;
    decltype(&DefSubclassProc) next = nullptr;

    explicit operator bool() const noexcept { return set && get && remove && next; }
};

const SubclassApi& subclass_api() noexcept {
    static const SubclassApi api = []() -> SubclassApi {
        const auto library = LoadLibraryExW(L"comctl32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library) {
            return {};
        }
        // Common Controls 5 also exposes subclass helpers by ordinal.
        const SubclassApi resolved{
            subclass_function<decltype(&SetWindowSubclass)>(library, "SetWindowSubclass", 410),
            subclass_function<decltype(&GetWindowSubclass)>(library, "GetWindowSubclass", 411),
            subclass_function<decltype(&RemoveWindowSubclass)>(library, "RemoveWindowSubclass", 412),
            subclass_function<decltype(&DefSubclassProc)>(library, "DefSubclassProc", 413),
        };
        if (!resolved) {
            FreeLibrary(library);
            return {};
        }
        // Keep one library reference for the lifetime of any registered callback.
        return resolved;
    }();
    return api;
}

}

PanelWindow::PanelWindow(OnMessage on_message) noexcept : on_message_(on_message) {}

bool PanelWindow::attach(HWND target) {
    if (!target || !on_message_) {
        return false;
    }
    const TryUpdate update(updating_);
    const auto thread = GetCurrentThreadId();
    if (!update || window_thread(target) != thread) {
        return false;
    }
    const auto& api = subclass_api();
    if (!api) {
        return false;
    }

    const auto attached = window();
    if (attached && attached != target) {
        return false;
    }
    const auto id = reinterpret_cast<UINT_PTR>(this);
    const auto reference = reinterpret_cast<DWORD_PTR>(this);
    DWORD_PTR registered = 0;
    const bool present = api.get(target, dispatch, id, &registered);
    if (present && registered != reference) {
        clear(target);
        return false;
    }
    owner_thread_ = thread;
    window_.store(target);
    if (present || api.set(target, dispatch, id, reference)) {
        return window() == target;
    }
    clear(target);
    return false;
}

bool PanelWindow::detach() {
    const TryUpdate update(updating_);
    if (!update) {
        return false;
    }
    const auto target = window();
    if (!target) {
        return true;
    }
    const auto thread = window_thread(target);
    if (thread != owner_thread_) {
        // The handle has expired or now belongs to a different thread or process.
        clear(target);
        return true;
    }
    if (thread != GetCurrentThreadId()) {
        return false;
    }
    if (owns_subclass(target) && !subclass_api().remove(target, dispatch, reinterpret_cast<UINT_PTR>(this))) {
        return false;
    }
    clear(target);
    return true;
}

HWND PanelWindow::window() const noexcept {
    return window_.load();
}

bool PanelWindow::owns_subclass(HWND target) const noexcept {
    DWORD_PTR reference = 0;
    return subclass_api().get(target, dispatch, reinterpret_cast<UINT_PTR>(this), &reference) &&
           reference == reinterpret_cast<DWORD_PTR>(this);
}

void PanelWindow::clear(HWND target) noexcept {
    window_.compare_exchange_strong(target, nullptr);
}

LRESULT CALLBACK PanelWindow::dispatch(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                        UINT_PTR id, DWORD_PTR reference) noexcept {
    auto* instance = reinterpret_cast<PanelWindow*>(reference);
    if (instance && id == reinterpret_cast<UINT_PTR>(instance)) {
        if (message == WM_NCDESTROY) {
            subclass_api().remove(window, dispatch, id);
            instance->clear(window);
        } else if (instance->window() == window && instance->on_message_(window, message, wparam, lparam)) {
            return 0;
        }
    }
    return subclass_api().next(window, message, wparam, lparam);
}

}
