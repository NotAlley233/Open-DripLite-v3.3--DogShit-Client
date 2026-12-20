#include "control/pipe_client.hpp"

#include <iostream>
#include <cstring>
#include <stdexcept>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

int main(int argc, char** argv) {
    try {
        require(argc == 2, "DLL path required");
        const auto library = LoadLibraryA(argv[1]);
        require(library != nullptr, "DLL load failed");
        FARPROC start_address = GetProcAddress(library, "opendrip_control_start");
        FARPROC stop_address = GetProcAddress(library, "opendrip_control_stop");
        require(start_address && stop_address, "control exports missing");
        static_assert(sizeof(start_address) == sizeof(int (*)()));
        int (*start)();
        int (*stop)();
        std::memcpy(&start, &start_address, sizeof(start));
        std::memcpy(&stop, &stop_address, sizeof(stop));
        require(stop() == OPENDRIP_OK && start() == OPENDRIP_OK && start() == OPENDRIP_ALREADY_STARTED,
                "pipe start idempotency");
        const auto pid = GetCurrentProcessId();
        auto reply = opendrip::control::request(pid, "GET 1\n");
        require(reply && reply->status == OPENDRIP_NOT_STARTED && reply->state.version == -1,
                "unstarted JVM was reported connected");
        for (const auto* invalid : {"GET 2\n", "GET 1 extra\n", "FPS 1 0 1 9\n", "unknown\n"}) {
            reply = opendrip::control::request(pid, invalid);
            require(reply && reply->status == OPENDRIP_INVALID_ARGUMENT, "malformed pipe request accepted");
        }
        // Stop while a local peer is connected but has not supplied any request.
        const auto name = opendrip::control::pipe_name(pid);
        require(WaitNamedPipeW(name.c_str(), 2000) != FALSE, "pipe not ready");
        {
            const opendrip::control::Handle idle_peer(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE,
                0, nullptr, OPEN_EXISTING, 0, nullptr));
            require(idle_peer.get() != INVALID_HANDLE_VALUE, "cannot connect idle peer");
            require(stop() == OPENDRIP_OK && stop() == OPENDRIP_OK, "pipe stop did not cancel pending I/O");
        }
        require(start() == OPENDRIP_OK, "pipe restart failed");
        reply = opendrip::control::request(pid, "GET 1\n");
        require(reply && reply->status == OPENDRIP_NOT_STARTED, "pipe restart lost JVM state");
        require(stop() == OPENDRIP_OK, "pipe stop while waiting for a client failed");
        FreeLibrary(library);
        std::cout << "local control pipe: malformed input, pending I/O cancellation and restart passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
