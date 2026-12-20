#include "chat_panel_clipboard.hpp"

#include <algorithm>
#include <cstring>
#include <memory>
#include <new>
#include <type_traits>

namespace opendrip {

namespace {

constexpr std::size_t paste_limit = 1024;
constexpr std::size_t selection_limit = 127;

bool on_owner_thread(HWND owner) noexcept {
    DWORD process = 0;
    const auto thread = GetWindowThreadProcessId(owner, &process);
    return thread == GetCurrentThreadId() && process == GetCurrentProcessId();
}

class Clipboard {
public:
    explicit Clipboard(HWND owner) noexcept : open_(owner && on_owner_thread(owner) && OpenClipboard(owner)) {}
    ~Clipboard() { if (open_) CloseClipboard(); }

    Clipboard(const Clipboard&) = delete;
    Clipboard& operator=(const Clipboard&) = delete;

    explicit operator bool() const noexcept { return open_; }

private:
    bool open_;
};

class LockedMemory {
public:
    explicit LockedMemory(HGLOBAL memory) noexcept : memory_(memory), data_(GlobalLock(memory)) {}
    ~LockedMemory() { if (data_) GlobalUnlock(memory_); }

    LockedMemory(const LockedMemory&) = delete;
    LockedMemory& operator=(const LockedMemory&) = delete;

    void* get() const noexcept { return data_; }

private:
    HGLOBAL memory_;
    void* data_;
};

struct FreeGlobal {
    void operator()(HGLOBAL memory) const noexcept { GlobalFree(memory); }
};

using GlobalMemory = std::unique_ptr<std::remove_pointer_t<HGLOBAL>, FreeGlobal>;

bool publish(HWND owner, UINT format, GlobalMemory& memory) noexcept {
    const Clipboard clipboard(owner);
    if (!clipboard || !EmptyClipboard() || !SetClipboardData(format, memory.get())) {
        return false;
    }
    memory.release();
    return true;
}

}

std::optional<std::string> read_panel_clipboard(HWND owner, bool byte_input) noexcept {
    const Clipboard clipboard(owner);
    if (!clipboard) {
        return std::nullopt;
    }

    const auto memory = GetClipboardData(byte_input ? CF_TEXT : CF_UNICODETEXT);
    if (!memory) {
        return std::nullopt;
    }
    const auto capacity = GlobalSize(memory);
    const LockedMemory lock(memory);
    if (!capacity || !lock.get()) {
        return std::nullopt;
    }
    if (byte_input) {
        const auto* text = static_cast<const char*>(lock.get());
        const auto* limit = text + std::min<std::size_t>(capacity, paste_limit + 1);
        const auto* end = std::find(text, limit, '\0');
        if (end == limit) {
            return std::nullopt;
        }
        try {
            return std::string(text, end);
        } catch (const std::bad_alloc&) {
            return std::nullopt;
        }
    }
    // A UTF-16 code unit consumes at least one UTF-8 byte in a valid string.
    const auto units = std::min<std::size_t>(capacity / sizeof(wchar_t), paste_limit + 1);
    const auto* text = static_cast<const wchar_t*>(lock.get());
    const auto* end = std::find(text, text + units, L'\0');
    if (end == text + units) {
        return std::nullopt;
    }
    if (end == text) {
        return std::string{};
    }

    const auto length = static_cast<int>(end - text);
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, length, nullptr, 0, nullptr, nullptr);
    if (bytes <= 0 || static_cast<std::size_t>(bytes) > paste_limit) {
        return std::nullopt;
    }
    try {
        std::string result(static_cast<std::size_t>(bytes), '\0');
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, length, result.data(), bytes,
                                nullptr, nullptr) == bytes) {
            return result;
        }
    } catch (const std::bad_alloc&) {
        return std::nullopt;
    }
    return std::nullopt;
}

bool write_panel_clipboard(HWND owner, std::string_view selection, bool byte_input) noexcept {
    if (selection.empty() || selection.size() > selection_limit ||
        selection.find('\0') != std::string_view::npos) {
        return false;
    }
    if (byte_input) {
        GlobalMemory memory(GlobalAlloc(GMEM_MOVEABLE, selection.size() + 1));
        if (!memory) {
            return false;
        }
        {
            const LockedMemory lock(memory.get());
            auto* text = static_cast<char*>(lock.get());
            if (!text) {
                return false;
            }
            std::memcpy(text, selection.data(), selection.size());
            text[selection.size()] = '\0';
        }
        return publish(owner, CF_TEXT, memory);
    }
    const auto bytes = static_cast<int>(selection.size());
    const int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, selection.data(), bytes, nullptr, 0);
    if (units <= 0) {
        return false;
    }

    const auto capacity = (static_cast<std::size_t>(units) + 1) * sizeof(wchar_t);
    GlobalMemory memory(GlobalAlloc(GMEM_MOVEABLE, capacity));
    if (!memory) {
        return false;
    }
    {
        const LockedMemory lock(memory.get());
        auto* text = static_cast<wchar_t*>(lock.get());
        if (!text || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, selection.data(), bytes, text, units) != units) {
            return false;
        }
        text[units] = L'\0';
    }

    return publish(owner, CF_UNICODETEXT, memory);
}

}
