#pragma once

#include "protocol.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <array>
#include <optional>

namespace opendrip::control {

class Handle {
public:
    explicit Handle(HANDLE value = nullptr) : value_(value) {}
    ~Handle() { if (value_ && value_ != INVALID_HANDLE_VALUE) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HANDLE get() const { return value_; }
private:
    HANDLE value_;
};

inline bool complete(HANDLE pipe, OVERLAPPED& operation, BOOL started, DWORD& bytes) {
    if (started) return true;
    if (GetLastError() != ERROR_IO_PENDING) return false;
    if (WaitForSingleObject(operation.hEvent, 2000) != WAIT_OBJECT_0) {
        CancelIoEx(pipe, &operation);
        GetOverlappedResult(pipe, &operation, &bytes, TRUE);
        return false;
    }
    return GetOverlappedResult(pipe, &operation, &bytes, FALSE) != FALSE;
}

inline std::optional<std::string> request_text(uint32_t pid, const std::string& command) {
    if (!pid) return std::nullopt;
    const auto name = pipe_name(pid);
    if (!WaitNamedPipeW(name.c_str(), 100)) return std::nullopt;
    const Handle pipe(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                  FILE_FLAG_OVERLAPPED, nullptr));
    if (pipe.get() == INVALID_HANDLE_VALUE) return std::nullopt;
    DWORD mode = PIPE_READMODE_MESSAGE;
    if (!SetNamedPipeHandleState(pipe.get(), &mode, nullptr, nullptr)) return std::nullopt;
    const Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event.get()) return std::nullopt;
    OVERLAPPED operation{};
    operation.hEvent = event.get();
    DWORD bytes = 0;
    const auto written = WriteFile(pipe.get(), command.data(), static_cast<DWORD>(command.size()), &bytes, &operation);
    if (!complete(pipe.get(), operation, written, bytes) || bytes != command.size()) return std::nullopt;
    ResetEvent(event.get());
    operation.Internal = operation.InternalHigh = 0;
    std::array<char, reply_buffer_size> buffer{};
    const auto read = ReadFile(pipe.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &bytes, &operation);
    if (!complete(pipe.get(), operation, read, bytes)) return std::nullopt;
    return std::string(buffer.data(), bytes);
}

inline std::optional<Reply> request(uint32_t pid, const std::string& command) {
    const auto text = request_text(pid, command);
    Reply reply;
    return text && decode(*text, reply) ? std::optional(reply) : std::nullopt;
}

inline std::optional<FieldsReply> request_fields(uint32_t pid, const std::string& command) {
    const auto text = request_text(pid, command);
    FieldsReply reply;
    return text && decode_fields(*text, reply) ? std::optional(reply) : std::nullopt;
}

}
