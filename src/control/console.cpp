#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>

#include "console.hpp"
#include "controller.hpp"
#include "ui_embedded.hpp"

#include <array>
#include <charconv>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace {

using opendrip::control::Handle;
namespace fs = std::filesystem;
constexpr uint16_t default_port = 37689;
constexpr std::string_view application_prefix = "{\"application\":\"OpenDrip\"";

struct Socket {
    SOCKET value = INVALID_SOCKET;
    explicit Socket(SOCKET socket = INVALID_SOCKET) : value(socket) {}
    ~Socket() { if (value != INVALID_SOCKET) closesocket(value); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
};

struct Options {
    uint16_t port = default_port;
    uint32_t pid = 0;
    fs::path data;
    bool serve = false;
    bool open_browser = true;
};

uint32_t number(const std::wstring& text) {
    if (text.empty() || text.find_first_not_of(L"0123456789") != std::wstring::npos)
        throw std::runtime_error("invalid numeric argument");
    const auto result = std::stoull(text);
    if (result > UINT32_MAX) throw std::runtime_error("invalid numeric argument");
    return static_cast<uint32_t>(result);
}

template<typename UInt>
bool decimal(std::string_view text, UInt& value) {
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

Options options(const std::vector<std::wstring>& arguments) {
    Options result;
    wchar_t local[32768]{};
    const auto length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, static_cast<DWORD>(std::size(local)));
    if (length && length < std::size(local)) result.data = fs::path(local) / L"OpenDrip";
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const auto& argument = arguments[index];
        if (argument == L"--serve") result.serve = true;
        else if (argument == L"--no-open") result.open_browser = false;
        else if ((argument == L"--pid" || argument == L"--port" || argument == L"--data-dir") &&
                 index + 1 < arguments.size()) {
            const auto& value = arguments[++index];
            if (argument == L"--pid") result.pid = number(value);
            else if (argument == L"--data-dir") result.data = value;
            else {
                const auto port = number(value);
                if (port > 65535) throw std::runtime_error("invalid port");
                result.port = static_cast<uint16_t>(port);
            }
        } else {
            throw std::runtime_error("usage: opendrip_injector --webui [--serve] [--pid PID] "
                                     "[--port PORT] [--data-dir PATH] [--no-open]");
        }
    }
    if (result.data.empty()) throw std::runtime_error("LOCALAPPDATA unavailable; use --data-dir");
    if (!result.serve && !result.port) throw std::runtime_error("automatic port requires --serve");
    return result;
}

using opendrip::control::Controller;

struct HttpRequest {
    std::string method, path, body;
    std::map<std::string, std::string> headers;
};

std::optional<HttpRequest> read_request(SOCKET socket) {
    std::string input;
    std::array<char, 2048> buffer{};
    size_t split;
    while ((split = input.find("\r\n\r\n")) == std::string::npos) {
        const auto count = recv(socket, buffer.data(), static_cast<int>(buffer.size()), 0);
        if (count <= 0 || input.size() + static_cast<size_t>(count) > 8192) return std::nullopt;
        input.append(buffer.data(), count);
    }
    HttpRequest result;
    std::istringstream lines(input.substr(0, split));
    std::string line, protocol, extra;
    std::getline(lines, line);
    std::istringstream first(line);
    if (!(first >> result.method >> result.path >> protocol) || (first >> extra) || protocol != "HTTP/1.1")
        return std::nullopt;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto colon = line.find(':');
        if (colon == std::string::npos) return std::nullopt;
        auto key = line.substr(0, colon);
        for (char& ch : key) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        auto value = line.substr(colon + 1);
        while (!value.empty() && value.front() == ' ') value.erase(value.begin());
        if (!result.headers.emplace(key, value).second) return std::nullopt;
    }
    uint32_t length = 0;
    const auto field = result.headers.find("content-length");
    if (field != result.headers.end()) {
        const uint32_t limit = result.path == "/api/settings" ? 65536 : 1024;
        if (!decimal(field->second, length) || length > limit) return std::nullopt;
    }
    if (result.headers.count("transfer-encoding")) return std::nullopt;
    result.body = input.substr(split + 4);
    while (result.body.size() < length) {
        const auto count = recv(socket, buffer.data(), static_cast<int>(buffer.size()), 0);
        if (count <= 0) return std::nullopt;
        result.body.append(buffer.data(), count);
    }
    if (result.body.size() != length) return std::nullopt;
    return result;
}

bool send_all(SOCKET socket, const std::string& text) {
    size_t sent = 0;
    while (sent < text.size()) {
        const auto count = send(socket, text.data() + sent, static_cast<int>(text.size() - sent), 0);
        if (count <= 0) return false;
        sent += static_cast<size_t>(count);
    }
    return true;
}

void respond(SOCKET socket, int status, const std::string& body, bool html = false) {
    const auto headers = "HTTP/1.1 " + std::to_string(status) + (status == 200 ? " OK" : " Error") +
        "\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
        "Content-Security-Policy: default-src 'self'; img-src 'self' data:; font-src 'self' data:; style-src 'self' 'unsafe-inline'; script-src 'self' 'unsafe-inline'; frame-ancestors 'none'\r\n"
        "Content-Type: " + (html ? std::string("text/html") : std::string("application/json")) +
        "; charset=utf-8\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n";
    send_all(socket, headers + body);
}

void handle_chat(SOCKET socket, const Controller& controller, const std::string& body) {
    const auto newline = body.find('\n');
    std::istringstream header(body.substr(0, newline));
    std::string pid_text, session_text, extra;
    uint32_t pid;
    uint64_t session;
    if (newline == std::string::npos || !(header >> pid_text >> session_text) || (header >> extra) ||
        !decimal(pid_text, pid) || !decimal(session_text, session) || !pid || !session) {
        respond(socket, 400, "{\"error\":\"invalid chat request\"}");
        return;
    }
    const auto message = std::string_view(body).substr(newline + 1);
    const auto reply = controller.chat(pid, session, message);
    const auto split = reply ? reply->find('\n') : std::string::npos;
    opendrip::control::Reply header_reply;
    if (split == std::string::npos || !opendrip::control::decode(reply->substr(0, split), header_reply)) {
        respond(socket, 409, "{\"error\":\"chat session unavailable\"}");
    } else if (header_reply.status == OPENDRIP_INVALID_ARGUMENT) {
        respond(socket, 400, "{\"error\":\"invalid chat text\"}");
    } else if (header_reply.status != OPENDRIP_OK) {
        respond(socket, 409, "{\"error\":\"chat session unavailable\"}");
    } else {
        respond(socket, 200, message.empty() ? reply->substr(split + 1) : "{\"sent\":true}");
    }
}

void handle(SOCKET socket, Controller& controller, uint16_t port) {
    const auto request = read_request(socket);
    if (!request) { respond(socket, 400, "{\"error\":\"invalid request\"}"); return; }
    const auto host = "127.0.0.1:" + std::to_string(port);
    const auto host_header = request->headers.find("host");
    if (host_header == request->headers.end() || host_header->second != host) {
        respond(socket, 403, "{\"error\":\"invalid host\"}"); return;
    }
    if (request->method == "GET" && request->path == "/") {
        respond(socket, 200, opendrip::control::index_html, true); return;
    }
    if (request->method == "GET" && (request->path == "/api/state" ||
        request->path == "/api/state?version=0" || request->path == "/api/state?version=1")) {
        controller.refresh();
        if (request->path != "/api/state") controller.select_version(request->path.back() - '0');
        respond(socket, 200, controller.json()); return;
    }
    const auto origin = request->headers.find("origin");
    if (request->method != "PUT" || origin == request->headers.end() || origin->second != "http://" + host) {
        respond(socket, 403, "{\"error\":\"same origin required\"}"); return;
    }
    if (request->path == "/api/chat") {
        handle_chat(socket, controller, request->body);
        return;
    }
    std::istringstream body(request->body);
    std::string extra;
    if (request->path == "/api/client") {
        std::string pid_text;
        uint32_t pid = 0;
        if (!(body >> pid_text) || (body >> extra) || !decimal(pid_text, pid) || !pid) {
            respond(socket, 400, "{\"error\":\"invalid client\"}"); return;
        }
        controller.select(pid);
        controller.refresh();
    } else if (request->path == "/api/settings") {
        using namespace opendrip::control;
        std::string pid_text, session_text;
        uint32_t pid;
        uint64_t session;
        int version;
        if (!(body >> pid_text >> session_text >> version) || !decimal(pid_text, pid) ||
            !decimal(session_text, session) || version < 0 || version > 1) {
            respond(socket, 400, "{\"error\":\"invalid settings context\"}"); return;
        }
        std::map<uint32_t, double> changes;
        std::string name, value_text;
        while (body >> name) {
            const auto* field = definition(name);
            double value;
            if (!(body >> value_text) || !field || !supported(*field, version)) {
                respond(socket, 400, "{\"error\":\"invalid setting\"}"); return;
            }
            std::istringstream number(value_text);
            number.imbue(std::locale::classic());
            if (!(number >> value) || (number >> extra) || !valid(*field, value) ||
                !valid(*field, canonical(*field, value)) ||
                !changes.emplace(static_cast<uint32_t>(field->field), canonical(*field, value)).second) {
                respond(socket, 400, "{\"error\":\"invalid setting\"}"); return;
            }
        }
        if (changes.empty()) {
            respond(socket, 400, "{\"error\":\"invalid setting\"}"); return;
        }
        if (!controller.matches(pid, session, version)) {
            respond(socket, 409, "{\"error\":\"客户端会话已切换，请刷新页面后重试\"}"); return;
        }
        if (!controller.save(version, changes)) {
            respond(socket, 500, "{\"error\":\"save failed\"}"); return;
        }
    } else { respond(socket, 404, "{\"error\":\"not found\"}"); return; }
    respond(socket, 200, controller.json());
}

void timeouts(SOCKET socket) {
    const DWORD millis = 2000;
    setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&millis), sizeof(millis));
    setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&millis), sizeof(millis));
}

std::optional<std::string> local_request(uint16_t port, const std::string& path, const std::string& body = {}) {
    const Socket socket(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (socket.value == INVALID_SOCKET) return std::nullopt;
    timeouts(socket.value);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    if (connect(socket.value, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR) return std::nullopt;
    const auto host = "127.0.0.1:" + std::to_string(port);
    const auto request = (body.empty() ? std::string("GET ") : std::string("PUT ")) + path + " HTTP/1.1\r\nHost: " + host +
        "\r\nOrigin: http://" + host + "\r\nConnection: close\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    if (!send_all(socket.value, request)) return std::nullopt;
    std::string response;
    std::array<char, 4096> buffer{};
    for (;;) {
        const auto count = recv(socket.value, buffer.data(), static_cast<int>(buffer.size()), 0);
        if (!count) break;
        if (count < 0) return std::nullopt;
        response.append(buffer.data(), count);
        // The launcher only needs the response status and application identifier.
        const auto headers_end = response.find("\r\n\r\n");
        if (headers_end != std::string::npos &&
            response.size() >= headers_end + 4 + application_prefix.size()) break;
        if (response.size() >= buffer.size()) return std::nullopt;
    }
    return response;
}

bool is_control_response(const std::optional<std::string>& response) {
    if (!response || response->rfind("HTTP/1.1 200 OK\r\n", 0) != 0) return false;
    const auto end = response->find("\r\n\r\n");
    return end != std::string::npos && response->compare(end + 4, application_prefix.size(), application_prefix) == 0;
}

std::wstring quote(const std::wstring& text) {
    std::wstring result = L"\"";
    size_t slashes = 0;
    for (wchar_t ch : text) {
        if (ch == L'\\') { ++slashes; continue; }
        result.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        result.push_back(ch);
        slashes = 0;
    }
    result.append(slashes * 2, L'\\');
    return result + L'"';
}

int launch(const Options& options) {
    auto response = local_request(options.port, "/api/state");
    if (!response) {
        wchar_t executable[32768]{};
        const auto length = GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable)));
        if (!length || length >= std::size(executable)) return 1;
        auto command = quote(executable) + L" --webui --serve --port " + std::to_wstring(options.port) + L" --pid " +
            std::to_wstring(options.pid) + L" --data-dir " + quote(options.data.wstring());
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &startup, &process)) return 1;
        const Handle thread(process.hThread), child(process.hProcess);
        for (int attempt = 0; attempt < 40 && !response; ++attempt) {
            if (WaitForSingleObject(child.get(), 50) == WAIT_OBJECT_0) break;
            response = local_request(options.port, "/api/state");
        }
    }
    if (!is_control_response(response)) return 1;
    if (options.pid && !is_control_response(local_request(options.port, "/api/client", std::to_string(options.pid))))
        return 1;
    if (!options.open_browser) return 0;
    const auto url = L"http://127.0.0.1:" + std::to_wstring(options.port) + L"/";
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32 ? 0 : 1;
}

int serve(const Options& options) {
    Controller controller(options.pid, options.data);
    const Socket listener(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (listener.value == INVALID_SOCKET) throw std::runtime_error("cannot create HTTP listener");
    const BOOL exclusive = TRUE;
    setsockopt(listener.value, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(options.port);
    if (bind(listener.value, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR ||
        listen(listener.value, 8) == SOCKET_ERROR) throw std::runtime_error("cannot bind local HTTP listener");
    int size = sizeof(address);
    getsockname(listener.value, reinterpret_cast<sockaddr*>(&address), &size);
    const auto port = ntohs(address.sin_port);
    std::cout << "http://127.0.0.1:" << port << "/" << std::endl;
    for (;;) {
        fd_set ready;
        FD_ZERO(&ready);
        FD_SET(listener.value, &ready);
        timeval timeout{0, 500000};
        const auto available = select(0, &ready, nullptr, nullptr, &timeout);
        if (available == SOCKET_ERROR) return 1;
        if (!available) { controller.refresh(); continue; }
        const Socket client(accept(listener.value, nullptr, nullptr));
        if (client.value == INVALID_SOCKET) return 1;
        timeouts(client.value);
        try { handle(client.value, controller, port); }
        catch (const std::exception&) { respond(client.value, 500, "{\"error\":\"local control failure\"}"); }
    }
}

}

int opendrip::control::run_console(const std::vector<std::wstring>& arguments) {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data)) return 1;
    int result = 1;
    try {
        const auto settings = options(arguments);
        result = settings.serve ? serve(settings) : launch(settings);
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; }
    WSACleanup();
    return result;
}
