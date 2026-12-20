#include "native_read_dispatch.hpp"

#include <algorithm>
#include <new>
#include <stdexcept>

namespace opendrip {

int32_t NativeReadDispatch::dispatch(const NativeReadRoute& route, const NativeReadCallbacks& callbacks) {
    if (!route.guarded) {
        return callbacks.forward();
    }
    const auto& description = route.thread_description;
    if (description && callbacks.read_descriptor && description->find(route.socket_filter) != std::wstring_view::npos) {
        prepare_socket(callbacks);
    }
    const bool query_thread = !description ||
        (!description->empty() && description->find(route.query_filter) != std::wstring_view::npos);
    if (query_thread && route.frame_context_valid &&
        ((callbacks.query_read_gate && callbacks.query_read_gate()) ||
         (callbacks.query_trail && callbacks.query_trail()))) {
        return 0;
    }
    return callbacks.forward();
}

void NativeReadDispatch::prepare_socket(const NativeReadCallbacks& callbacks) {
    const auto fd = callbacks.read_descriptor();
    if (!fd || !callbacks.set_socket_mode) {
        return;
    }
    const auto socket = static_cast<int64_t>(*fd);
    const std::lock_guard lock(sockets_mutex_);
    if (std::find(sockets_.begin(), sockets_.end(), socket) != sockets_.end()) {
        return;
    }
    try {
        sockets_.push_back(socket);
    } catch (const std::bad_alloc&) {
        return;
    } catch (const std::length_error&) {
        return;
    }
    uint32_t mode = 0;
    const auto status = callbacks.set_socket_mode(socket, mode);
    if (!status || *status == -1 || mode != 0) {
        sockets_.pop_back();
        return;
    }
    mode = 1;
    callbacks.set_socket_mode(socket, mode);
}

void NativeReadDispatch::reset_sockets(const NativeReadSocketMode& set_socket_mode) {
    const std::lock_guard lock(sockets_mutex_);
    if (set_socket_mode) {
        for (const auto socket : sockets_) {
            uint32_t mode = 0;
            set_socket_mode(socket, mode);
        }
    }
    sockets_.clear();
}

}
