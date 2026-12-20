#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

namespace opendrip {

struct NativeReadRoute {
    bool guarded = false;
    bool frame_context_valid = false;
    std::optional<std::wstring_view> thread_description;
    std::wstring_view query_filter;
    std::wstring_view socket_filter;
};

// The host resolves fd:I and supplies ioctlsocket(FIONBIO). Both operations
// can be unavailable. Socket IDs are sign-extended from the Java int field.
using NativeReadSocketMode = std::function<std::optional<int32_t>(int64_t, uint32_t&)>;

struct NativeReadCallbacks {
    std::function<int32_t()> forward;
    std::function<std::optional<int32_t>()> read_descriptor;
    NativeReadSocketMode set_socket_mode;
    std::function<bool()> query_read_gate;
    std::function<bool()> query_trail;
};

class NativeReadDispatch {
public:
    int32_t dispatch(const NativeReadRoute& route, const NativeReadCallbacks& callbacks);
    void reset_sockets(const NativeReadSocketMode& set_socket_mode);

private:
    void prepare_socket(const NativeReadCallbacks& callbacks);

    std::mutex sockets_mutex_;
    std::vector<int64_t> sockets_;
};

}
