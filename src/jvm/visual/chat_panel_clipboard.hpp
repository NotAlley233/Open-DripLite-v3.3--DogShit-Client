#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <optional>
#include <string>
#include <string_view>

namespace opendrip {

std::optional<std::string> read_panel_clipboard(HWND owner, bool byte_input) noexcept;
bool write_panel_clipboard(HWND owner, std::string_view selection, bool byte_input) noexcept;

}
