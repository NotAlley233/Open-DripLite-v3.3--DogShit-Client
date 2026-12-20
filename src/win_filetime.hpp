#pragma once

#include <cstdint>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace opendrip {

inline std::uint64_t windows_filetime_ticks() noexcept {
    using ReadFileTime = decltype(&GetSystemTimeAsFileTime);
    static const auto precise = reinterpret_cast<ReadFileTime>(reinterpret_cast<void*>(GetProcAddress(
        GetModuleHandleW(L"kernel32.dll"), "GetSystemTimePreciseAsFileTime")));
    FILETIME value{};
    (precise ? precise : &GetSystemTimeAsFileTime)(&value);
    return (static_cast<std::uint64_t>(value.dwHighDateTime) << 32) | value.dwLowDateTime;
}

constexpr std::int64_t unix_filetime_microseconds(std::uint64_t ticks) noexcept {
    const std::uint64_t unix_ticks = ticks - 116'444'736'000'000'000ULL;
    if (unix_ticks < (std::uint64_t{1} << 63)) {
        return static_cast<std::int64_t>(unix_ticks / 10);
    }
    return -static_cast<std::int64_t>((0 - unix_ticks) / 10);
}

inline std::uint64_t windows_unix_millis() noexcept {
    return static_cast<std::uint64_t>(unix_filetime_microseconds(windows_filetime_ticks()) / 1000);
}

}
