#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace opendrip {

// Reads a process environment variable as a wide string. Returns an empty
// string when the variable is unset or unreadable.
std::wstring nio_environment(const wchar_t* name);

// Queries the current thread's Windows description. nullopt means the API is
// unavailable or the call failed.
std::optional<std::wstring> current_nio_thread_description();

// The local opt-in filter requires a known, non-empty thread description.
// In the original wrappers a failed lookup can reach the module query.
bool nio_thread_eligible(std::wstring_view filter, const std::optional<std::wstring>& description);

// Production gate. The original filter text is outside both images, so the
// default configuration forwards. OPENDRIP_NIO_THREAD_FILTER opts in and
// OPENDRIP_TEST_NIO_THREAD=1 is the fixture override.
bool production_nio_filter_configured();
bool production_nio_thread_eligible();

}  // namespace opendrip
