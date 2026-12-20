#include "jvm/native_read_dispatch.hpp"

#include <iomanip>
#include <iostream>
#include <string>

namespace {

struct SocketInput {
    bool available;
    int32_t first_status;
    uint32_t first_output;
    bool second_available;

    std::optional<int32_t> set_mode(int64_t socket, uint32_t& mode) const {
        if (!available || (mode == 1 && !second_available)) {
            return std::nullopt;
        }
        std::cout << "socket " << socket << ' ' << mode << '\n';
        if (mode == 0) {
            mode = first_output;
            return first_status;
        }
        return 0;
    }
};

std::function<bool()> query(int module, bool enabled, bool result) {
    if (!enabled) {
        return {};
    }
    return [module, result] {
        std::cout << "probe " << module << '\n';
        return result;
    };
}

bool step(opendrip::NativeReadDispatch& dispatch) {
    using namespace opendrip;
    NativeReadRoute route;
    bool describes_thread, has_descriptor, fd_found, enable_gate, gate_holds, enable_trail, trail_holds;
    int32_t fd, native_result;
    std::string description, query_filter, socket_filter;
    SocketInput socket;
    if (!(std::cin >> route.guarded >> route.frame_context_valid >> describes_thread >> std::quoted(description) >>
          std::quoted(query_filter) >> std::quoted(socket_filter) >> has_descriptor >> fd_found >> fd >>
          socket.available >> socket.first_status >> socket.first_output >> socket.second_available >>
          enable_gate >> gate_holds >> enable_trail >> trail_holds >> native_result)) {
        return false;
    }
    const std::wstring description_w(description.begin(), description.end());
    const std::wstring query_w(query_filter.begin(), query_filter.end());
    const std::wstring socket_w(socket_filter.begin(), socket_filter.end());
    if (describes_thread) {
        route.thread_description = description_w;
    }
    route.query_filter = query_w;
    route.socket_filter = socket_w;
    NativeReadCallbacks callbacks;
    callbacks.forward = [native_result] {
        std::cout << "forward\n";
        return native_result;
    };
    if (has_descriptor) {
        callbacks.read_descriptor = [fd_found, fd]() -> std::optional<int32_t> {
            if (fd_found) {
                std::cout << "fd " << fd << '\n';
                return fd;
            }
            return std::nullopt;
        };
    }
    callbacks.set_socket_mode = [&socket](int64_t handle, uint32_t& mode) { return socket.set_mode(handle, mode); };
    callbacks.query_read_gate = query(11, enable_gate, gate_holds);
    callbacks.query_trail = query(16, enable_trail, trail_holds);
    const auto result = dispatch.dispatch(route, callbacks);
    std::cout << "result " << result << '\n';
    return true;
}

}

int main() {
    using namespace opendrip;
    NativeReadDispatch dispatch;
    char command;
    while (std::cin >> command) {
        if (command == 'n') {
            dispatch.reset_sockets({});
        } else if (command == 'k') {
            int32_t fd;
            if (!(std::cin >> fd)) {
                return 1;
            }
            const NativeReadRoute route{true, false, L"fixture", L"fixture", L"fixture"};
            NativeReadCallbacks callbacks;
            callbacks.forward = [] { return 0; };
            callbacks.read_descriptor = [fd] { return fd; };
            callbacks.set_socket_mode = [](int64_t, uint32_t&) { return 0; };
            dispatch.dispatch(route, callbacks);
        } else if (command == 'r') {
            bool ioctl_available;
            if (!(std::cin >> ioctl_available)) {
                return 1;
            }
            const SocketInput socket{ioctl_available, 0, 0, true};
            dispatch.reset_sockets([&socket](int64_t handle, uint32_t& mode) { return socket.set_mode(handle, mode); });
        } else if (command != 'd' || !step(dispatch)) {
            return 1;
        }
    }
    return std::cin.eof() ? 0 : 1;
}
