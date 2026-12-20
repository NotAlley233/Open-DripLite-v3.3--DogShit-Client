#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdio>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace opendrip {

using LegacyVsprintf = int (__cdecl*)(char*, std::size_t, const char*, va_list);

inline LegacyVsprintf legacy_vsprintf_s() noexcept {
    // The original client loads vsprintf_s from msvcrt.dll and keeps the module loaded.
    static const auto library = LoadLibraryExW(L"msvcrt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto address = library ? GetProcAddress(library, "vsprintf_s") : nullptr;
    return reinterpret_cast<LegacyVsprintf>(reinterpret_cast<void*>(address));
}

template <std::size_t N>
bool legacy_format(char (&buffer)[N], const char* pattern, ...) noexcept {
    buffer[0] = '\0';
    if (!pattern) {
        return false;
    }
    va_list arguments;
    va_start(arguments, pattern);
    const auto formatter = legacy_vsprintf_s();
    const int length = formatter ? formatter(buffer, N, pattern, arguments) :
                                   std::vsnprintf(buffer, N, pattern, arguments);
    va_end(arguments);
    if (length < 0 || static_cast<std::size_t>(length) >= N) {
        buffer[0] = '\0';
        return false;
    }
    return true;
}

} // namespace opendrip
