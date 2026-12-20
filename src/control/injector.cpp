#include "injector.hpp"
#include "console.hpp"
#include "pipe_client.hpp"

#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <fstream>
#include <iostream>
#include <optional>
#include <thread>

namespace opendrip::injector {
namespace {

using control::Handle;

struct Module {
    uintptr_t base = 0;
    std::filesystem::path path;
};

std::vector<Module> modules(DWORD pid) {
    HANDLE snapshot = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 4; ++attempt) {
        snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        if (snapshot != INVALID_HANDLE_VALUE || GetLastError() != ERROR_BAD_LENGTH) break;
    }
    const Handle owned(snapshot);
    std::vector<Module> result;
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (snapshot != INVALID_HANDLE_VALUE && Module32FirstW(snapshot, &entry)) {
        do {
            result.push_back({reinterpret_cast<uintptr_t>(entry.modBaseAddr), entry.szExePath});
        } while (Module32NextW(snapshot, &entry));
    }
    return result;
}

std::optional<Module> named_module(const std::vector<Module>& loaded, const std::wstring& filename) {
    for (const auto& module : loaded) {
        if (_wcsicmp(module.path.filename().c_str(), filename.c_str()) == 0) return module;
    }
    return std::nullopt;
}

bool native_x64(HANDLE process, std::wstring& error) {
    using QueryArchitecture = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    const auto query = reinterpret_cast<QueryArchitecture>(reinterpret_cast<void*>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2")));
    if (query) {
        USHORT target = 0, native = 0;
        if (!query(process, &target, &native)) {
            error = L"Cannot read target architecture: " + windows_error(GetLastError());
            return false;
        }
        if (target == IMAGE_FILE_MACHINE_UNKNOWN && native == IMAGE_FILE_MACHINE_AMD64) return true;
    } else {
        BOOL wow64 = FALSE;
        SYSTEM_INFO system{};
        GetNativeSystemInfo(&system);
        if (!IsWow64Process(process, &wow64)) {
            error = L"Cannot read target architecture: " + windows_error(GetLastError());
            return false;
        }
        if (!wow64 && system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) return true;
    }
    error = L"The target must be a Windows x64 JVM.";
    return false;
}

bool client_image(const std::filesystem::path& path, std::wstring& error) {
    std::ifstream input(path, std::ios::binary);
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 pe{};
    if (input.read(reinterpret_cast<char*>(&dos), sizeof(dos)) &&
        dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew >= static_cast<LONG>(sizeof(dos))) {
        input.seekg(dos.e_lfanew);
        if (input.read(reinterpret_cast<char*>(&pe), sizeof(pe)) &&
            pe.Signature == IMAGE_NT_SIGNATURE && pe.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
            pe.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
            (pe.FileHeader.Characteristics & IMAGE_FILE_DLL)) return true;
    }
    error = L"Select a valid Windows x64 client DLL: " + path.wstring();
    return false;
}

BOOL CALLBACK window_title(HWND window, LPARAM data) {
    if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER)) return TRUE;
    wchar_t text[1024]{};
    if (!GetWindowTextW(window, text, static_cast<int>(std::size(text)))) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    auto& entries = *reinterpret_cast<std::vector<Target>*>(data);
    const auto found = std::find_if(entries.begin(), entries.end(), [pid](const Target& entry) {
        return entry.pid == pid;
    });
    if (found == entries.end()) return TRUE;
    std::wstring title(text), lower(title);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    if (lower.find(L"minecraft") != std::wstring::npos ||
        lower.find(L"lunar client") != std::wstring::npos || lower.find(L"badlion") != std::wstring::npos) {
        found->title = std::move(title);
    }
    return TRUE;
}

uintptr_t remote_load_library(DWORD pid, std::wstring& error) {
    const auto address = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    HMODULE owner = nullptr;
    if (!address || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(address), &owner)) {
        error = L"Cannot resolve LoadLibraryW: " + windows_error(GetLastError());
        return 0;
    }
    wchar_t path[32768]{};
    const auto length = GetModuleFileNameW(owner, path, static_cast<DWORD>(std::size(path)));
    if (!length || length >= std::size(path)) {
        error = L"Cannot read the LoadLibraryW module path.";
        return 0;
    }
    const auto remote = named_module(modules(pid), std::filesystem::path(path).filename().wstring());
    if (!remote) {
        error = L"The LoadLibraryW owner module is unavailable in the target.";
        return 0;
    }
    return remote->base + (reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(owner));
}

bool load_client(HANDLE process, const Options& options, const std::filesystem::path& dll,
                 const std::atomic<bool>& cancelled, std::wstring& error) {
    const auto entry = remote_load_library(options.pid, error);
    if (!entry) return false;
    const auto text = dll.wstring();
    const auto bytes = (text.size() + 1) * sizeof(wchar_t);
    auto* remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        error = L"VirtualAllocEx failed: " + windows_error(GetLastError());
        return false;
    }
    SIZE_T written = 0;
    if (!WriteProcessMemory(process, remote, text.c_str(), bytes, &written) || written != bytes) {
        error = L"WriteProcessMemory failed: " + windows_error(GetLastError());
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        return false;
    }
    const Handle thread(CreateRemoteThread(process, nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(entry), remote, 0, nullptr));
    if (!thread.get()) {
        error = L"CreateRemoteThread failed: " + windows_error(GetLastError());
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        return false;
    }
    const auto deadline = GetTickCount64() + 30000;
    for (;;) {
        const auto wait = WaitForSingleObject(thread.get(), 100);
        if (wait == WAIT_OBJECT_0) break;
        if (wait == WAIT_FAILED || cancelled || GetTickCount64() >= deadline) {
            // The target thread can still read the argument after this process exits.
            error = L"Stopped waiting for LoadLibraryW. The target may still finish loading; "
                    L"do not inject again until its status is known.";
            return false;
        }
    }
    VirtualFreeEx(process, remote, 0, MEM_RELEASE);
    if (WaitForSingleObject(process, 0) == WAIT_OBJECT_0) {
        error = L"The target exited while loading the client.";
        return false;
    }
    // The thread's DWORD result truncates an x64 HMODULE. Enumerate the full module address instead.
    const auto loaded = modules(options.pid);
    const auto module = named_module(loaded, dll.filename().wstring());
    std::error_code file_error;
    if (!module || !std::filesystem::equivalent(module->path, dll, file_error)) {
        error = L"LoadLibraryW completed, but the requested DLL is absent from the target.";
        return false;
    }
    return true;
}

}

static std::filesystem::path executable_path() {
    wchar_t path[32768]{};
    const auto length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    return length && length < std::size(path) ? std::filesystem::path(path) : std::filesystem::path{};
}

std::filesystem::path directory() {
    return executable_path().parent_path();
}

std::wstring windows_error(DWORD code) {
    wchar_t buffer[512]{};
    const auto size = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, 0, buffer, static_cast<DWORD>(std::size(buffer)), nullptr);
    std::wstring result = size ? std::wstring(buffer, size) : L"Windows error " + std::to_wstring(code);
    while (!result.empty() && std::iswspace(result.back())) result.pop_back();
    return result;
}

std::wstring quote(const std::wstring& value) {
    std::wstring result = L"\"";
    size_t slashes = 0;
    for (const auto ch : value) {
        if (ch == L'\\') { ++slashes; continue; }
        result.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        result.push_back(ch);
        slashes = 0;
    }
    result.append(slashes * 2, L'\\');
    return result + L'"';
}

std::string utf8(const std::wstring& value) {
    if (value.empty()) return {};
    const auto size = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                                        nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                       result.data(), size, nullptr, nullptr);
    return result;
}

std::vector<Target> targets(bool game_windows_only) {
    std::vector<Target> result;
    const Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (snapshot.get() != INVALID_HANDLE_VALUE && Process32FirstW(snapshot.get(), &entry)) {
        do {
            if (game_windows_only && _wcsicmp(entry.szExeFile, L"java.exe") != 0 &&
                _wcsicmp(entry.szExeFile, L"javaw.exe") != 0) continue;
            if (named_module(modules(entry.th32ProcessID), L"jvm.dll")) {
                result.push_back({entry.th32ProcessID, entry.szExeFile, {}});
            }
        } while (Process32NextW(snapshot.get(), &entry));
    }
    EnumWindows(window_title, reinterpret_cast<LPARAM>(&result));
    if (game_windows_only) {
        result.erase(std::remove_if(result.begin(), result.end(), [](const Target& target) {
            return target.title.empty();
        }), result.end());
    }
    std::sort(result.begin(), result.end(), [](const Target& a, const Target& b) { return a.pid < b.pid; });
    return result;
}

bool open_controls(DWORD pid, std::wstring& error) {
    const auto executable = executable_path();
    if (executable.empty()) {
        error = L"Cannot resolve the injector executable to open the WebUI.";
        return false;
    }
    const auto folder = executable.parent_path();
    auto command = quote(executable.wstring()) + L" --webui --pid " + std::to_wstring(pid);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, folder.c_str(), &startup, &child)) {
        error = L"Cannot start the WebUI console: " + windows_error(GetLastError());
        return false;
    }
    const Handle process(child.hProcess), thread(child.hThread);
    if (WaitForSingleObject(process.get(), 15000) != WAIT_OBJECT_0) {
        error = L"The client is ready, but the WebUI launcher has not finished.";
        return false;
    }
    DWORD exit = 1;
    if (!GetExitCodeProcess(process.get(), &exit) || exit != 0) {
        error = L"The client is ready, but the WebUI could not open. Run opendrip_injector.exe --webui --pid " +
                std::to_wstring(pid) + L" to retry.";
        return false;
    }
    return true;
}

Result run(const Options& options, const std::atomic<bool>& cancelled, const Progress& progress) {
    Result result;
    const auto fail = [&](std::wstring error) {
        result.error = std::move(error);
        progress(Stage::failed, result.error);
        return result;
    };
    std::error_code path_error;
    const auto dll = std::filesystem::canonical(options.dll, path_error);
    if (path_error || !std::filesystem::is_regular_file(dll)) return fail(L"DLL not found: " + options.dll.wstring());
    if (!client_image(dll, result.error)) return fail(result.error);
    const Handle process(OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
        PROCESS_VM_WRITE | PROCESS_VM_READ | SYNCHRONIZE, FALSE, options.pid));
    if (!process.get()) return fail(L"OpenProcess failed: " + windows_error(GetLastError()));
    if (!native_x64(process.get(), result.error)) return fail(result.error);
    const auto loaded = modules(options.pid);
    if (!named_module(loaded, L"jvm.dll")) return fail(L"The target does not have jvm.dll loaded.");
    if (const auto previous = named_module(loaded, dll.filename().wstring())) {
        if (!std::filesystem::equivalent(previous->path, dll, path_error)) {
            return fail(L"A client DLL with the same name is already loaded from another folder. "
                        L"Restart the target before loading this build.");
        }
        progress(Stage::waiting, L"Client DLL is already loaded. Checking its control pipe...");
    } else {
        progress(Stage::loading, L"Loading the client into PID " + std::to_wstring(options.pid) + L"...");
        if (!load_client(process.get(), options, dll, cancelled, result.error)) return fail(result.error);
        progress(Stage::waiting, L"LoadLibraryW loaded " + dll.wstring() + L" into PID " + std::to_wstring(options.pid) + L".");
    }
    result.loaded = true;
    if (!options.wait && !options.open) return result;
    progress(Stage::waiting, L"Waiting for the client control pipe...");
    const auto deadline = GetTickCount64() + 35000;
    while (!cancelled && GetTickCount64() < deadline) {
        if (WaitForSingleObject(process.get(), 0) == WAIT_OBJECT_0) return fail(L"The target exited during startup.");
        const auto reply = control::request(options.pid, "GET 1\n");
        if (reply && reply->status == OPENDRIP_OK && reply->state.session && reply->state.version >= 0 && reply->state.version < 2) {
            result.ready = true;
            result.version = reply->state.version;
            progress(Stage::ready, L"Client ready | Minecraft " +
                std::wstring(result.version == 0 ? L"1.8.9" : L"1.21.4") + L" | session " +
                std::to_wstring(reply->state.session));
            if (options.open && !open_controls(options.pid, result.error)) {
                progress(Stage::ready, result.error);
            }
            return result;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
    return fail(cancelled ? L"Stopped watching client startup." :
        L"The DLL loaded, but its control pipe did not become ready within 35 seconds. "
        L"Check the game version and client log before retrying.");
}

}

namespace {

void output(const std::wstring& text) {
    std::cout << opendrip::injector::utf8(text) << std::endl;
}

void usage() {
    std::cout << "DripLite injector | Windows x64\n"
        "  opendrip_injector.exe                         interactive automatic injector\n"
        "  opendrip_injector.exe --list                  list JVM processes\n"
        "  opendrip_injector.exe --list-targets          list detected game windows\n"
        "  opendrip_injector.exe --pid <PID> [--dll <path>] [--wait] [--open]\n"
        "  opendrip_injector.exe --ui [--pid <PID>] [--dll <path>] [--no-open]\n"
        "  opendrip_injector.exe --webui [--pid <PID>] [--no-open]\n"
        "  --wait checks client readiness; --open also opens the WebUI.\n"
        "  The default DLL is libdrip_lite.dll beside this executable.\n";
}

bool parse_pid(const std::wstring& text, DWORD& result) {
    if (text.empty() || !std::all_of(text.begin(), text.end(), [](wchar_t ch) { return ch >= L'0' && ch <= L'9'; })) return false;
    try {
        const auto value = std::stoull(text);
        if (!value || value > MAXDWORD) return false;
        result = static_cast<DWORD>(value);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

}

int main() {
    using namespace opendrip::injector;
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    int argc = 0;
    auto** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;
    std::vector<std::wstring> arguments(argv + 1, argv + argc);
    LocalFree(argv);
    try {
        if (!arguments.empty() && arguments.front() == L"--webui") {
            arguments.erase(arguments.begin());
            return opendrip::control::run_console(arguments);
        }
        Options options;
        options.dll = directory() / L"libdrip_lite.dll";
        bool interactive = arguments.empty(), no_open = false;
        if (arguments.size() == 1 && (arguments[0] == L"--help" || arguments[0] == L"-h")) {
            usage();
            return 0;
        }
        if (arguments.size() == 1 && (arguments[0] == L"--list" || arguments[0] == L"--list-targets")) {
            for (const auto& target : targets(arguments[0] == L"--list-targets")) {
                output(std::to_wstring(target.pid) + L" | " + target.executable + L" | " + target.title);
            }
            return 0;
        }
        bool have_pid = false, have_dll = false;
        for (size_t i = 0; i < arguments.size(); ++i) {
            const auto& argument = arguments[i];
            if (argument == L"--pid" && !have_pid && i + 1 < arguments.size()) {
                have_pid = true;
                if (!parse_pid(arguments[++i], options.pid)) { usage(); return 1; }
            } else if (argument == L"--dll" && !have_dll && i + 1 < arguments.size()) {
                have_dll = true;
                options.dll = arguments[++i];
            } else if (argument == L"--ui") interactive = true;
            else if (argument == L"--wait") options.wait = true;
            else if (argument == L"--open") options.open = true;
            else if (argument == L"--no-open") no_open = true;
            else { usage(); return 1; }
        }
        if (interactive) {
            options.wait = true;
            options.open = !no_open;
            return console(options);
        }
        if (!options.pid || no_open) { usage(); return 1; }
        const std::atomic<bool> cancelled{false};
        const auto result = run(options, cancelled, [](Stage, const std::wstring& message) { output(message); });
        if (!result.error.empty()) return result.ready ? 4 : result.loaded ? 3 : 2;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Injector failed: " << error.what() << '\n';
        return 1;
    }
}
