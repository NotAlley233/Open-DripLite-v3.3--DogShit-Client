#include "nio_thread_filter.hpp"

#include <windows.h>

namespace opendrip {

std::wstring nio_environment(const wchar_t* name) {
    const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (!size) {
        return {};
    }
    std::wstring value(size, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), size);
    if (!written || written >= size) {
        return {};
    }
    value.resize(written);
    return value;
}

std::optional<std::wstring> current_nio_thread_description() {
    using GetThreadDescriptionFn = HRESULT(WINAPI*)(HANDLE, PWSTR*);
    static const auto function = reinterpret_cast<GetThreadDescriptionFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription")));
    if (!function) {
        return std::nullopt;
    }
    PWSTR raw = nullptr;
    if (FAILED(function(GetCurrentThread(), &raw))) {
        return std::nullopt;
    }
    std::wstring value = raw ? raw : L"";
    if (raw) {
        LocalFree(raw);
    }
    return value;
}

bool nio_thread_eligible(std::wstring_view filter, const std::optional<std::wstring>& description) {
    return !filter.empty() && description && !description->empty() &&
           description->find(filter) != std::wstring::npos;
}

namespace {

bool test_nio_thread() {
    static const bool test_thread = nio_environment(L"OPENDRIP_TEST_NIO_THREAD") == L"1";
    return test_thread;
}

const std::wstring& production_nio_filter() {
    static const std::wstring filter = nio_environment(L"OPENDRIP_NIO_THREAD_FILTER");
    return filter;
}

}  // namespace

bool production_nio_filter_configured() {
    return test_nio_thread() || !production_nio_filter().empty();
}

bool production_nio_thread_eligible() {
    if (test_nio_thread()) {
        return true;
    }
    const auto& filter = production_nio_filter();
    if (filter.empty()) {
        return false;
    }
    return nio_thread_eligible(filter, current_nio_thread_description());
}

}  // namespace opendrip
