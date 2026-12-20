#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace opendrip {

using LegacyCrtCType = int (__cdecl*)(int);

inline LegacyCrtCType legacy_crt_ctype(const char* name) noexcept {
    // Retain the system library while callers hold its classifier pointers.
    static const auto library = LoadLibraryExW(L"msvcrt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto address = library ? GetProcAddress(library, name) : nullptr;
    return reinterpret_cast<LegacyCrtCType>(reinterpret_cast<void*>(address));
}

}
