#include "protocol.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <array>
#include <mutex>

namespace {

struct PipeServer {
    std::mutex mutex;
    HANDLE stop = nullptr;
    HANDLE thread = nullptr;
    HANDLE first_pipe = INVALID_HANDLE_VALUE;
} server;

HANDLE create_pipe() {
    const auto name = opendrip::control::pipe_name(GetCurrentProcessId());
    return CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, opendrip::control::reply_buffer_size, 4096, 0, nullptr);
}

bool finish_io(HANDLE pipe, OVERLAPPED& operation, BOOL started, DWORD& transferred, DWORD timeout = 2000) {
    if (started) return true;
    if (GetLastError() != ERROR_IO_PENDING) return false;
    const HANDLE waits[]{server.stop, operation.hEvent};
    const auto result = WaitForMultipleObjects(2, waits, FALSE, timeout);
    if (result != WAIT_OBJECT_0 + 1) {
        CancelIoEx(pipe, &operation);
        GetOverlappedResult(pipe, &operation, &transferred, TRUE);
        return false;
    }
    return GetOverlappedResult(pipe, &operation, &transferred, FALSE) != FALSE;
}

DWORD WINAPI serve(void*) {
    HANDLE pipe = server.first_pipe;
    for (;;) {
        OVERLAPPED operation{};
        operation.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!operation.hEvent) break;
        DWORD transferred = 0;
        const auto connected = ConnectNamedPipe(pipe, &operation);
        const auto error = connected ? ERROR_SUCCESS : GetLastError();
        SetLastError(error);
        const bool ready = error == ERROR_PIPE_CONNECTED ||
            finish_io(pipe, operation, connected, transferred, INFINITE);
        if (ready && WaitForSingleObject(server.stop, 0) != WAIT_OBJECT_0) {
            std::array<char, 2048> request{};
            ResetEvent(operation.hEvent);
            operation.Internal = operation.InternalHigh = 0;
            const auto reading = ReadFile(pipe, request.data(), static_cast<DWORD>(request.size()), &transferred, &operation);
            if (finish_io(pipe, operation, reading, transferred) && transferred > 0) {
                const auto reply = opendrip::control::respond_request(std::string(request.data(), transferred));
                ResetEvent(operation.hEvent);
                operation.Internal = operation.InternalHigh = 0;
                const auto writing = WriteFile(pipe, reply.data(), static_cast<DWORD>(reply.size()), &transferred, &operation);
                if (finish_io(pipe, operation, writing, transferred)) {
                    // DisconnectNamedPipe discards unread data. Wait for the one-request
                    // client to close after reading, with cancellable, bounded I/O.
                    ResetEvent(operation.hEvent);
                    operation.Internal = operation.InternalHigh = 0;
                    char closed;
                    const auto waiting = ReadFile(pipe, &closed, 1, &transferred, &operation);
                    finish_io(pipe, operation, waiting, transferred);
                }
            }
        }
        DisconnectNamedPipe(pipe);
        CloseHandle(operation.hEvent);
        if (WaitForSingleObject(server.stop, 0) == WAIT_OBJECT_0) {
            CloseHandle(pipe);
            return 0;
        }
    }
    if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);
    return 1;
}

}

int opendrip_control_start() {
    const std::lock_guard lock(server.mutex);
    if (server.thread && WaitForSingleObject(server.thread, 0) == WAIT_TIMEOUT) {
        return OPENDRIP_ALREADY_STARTED;
    }
    if (server.thread) CloseHandle(server.thread);
    if (server.stop) CloseHandle(server.stop);
    server.thread = server.stop = nullptr;
    server.first_pipe = create_pipe();
    if (server.first_pipe == INVALID_HANDLE_VALUE) return OPENDRIP_HOST_FAILURE;
    server.stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    // In-flight callers can still enter the registered JNI proxy after a stop.
    // Retain this module just as the existing LWJGL forwarding path requires.
    HMODULE retained = nullptr;
    const bool pinned = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&opendrip_control_start), &retained) != FALSE;
    if (server.stop && pinned) server.thread = CreateThread(nullptr, 0, serve, nullptr, 0, nullptr);
    if (!server.thread) {
        CloseHandle(server.first_pipe);
        if (server.stop) CloseHandle(server.stop);
        server.stop = nullptr;
        return OPENDRIP_HOST_FAILURE;
    }
    return OPENDRIP_OK;
}

int opendrip_control_stop() {
    const std::lock_guard lock(server.mutex);
    if (!server.thread) return OPENDRIP_OK;
    SetEvent(server.stop);
    WaitForSingleObject(server.thread, INFINITE);
    CloseHandle(server.thread);
    CloseHandle(server.stop);
    server.thread = server.stop = nullptr;
    return OPENDRIP_OK;
}
