#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <opendrip/bootstrap.h>

#include <cstring>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template<typename Function>
Function entry(HMODULE library, const char* name) {
    const auto address = GetProcAddress(library, name);
    require(address != nullptr, "missing bootstrap export");
    Function result;
    static_assert(sizeof(result) == sizeof(address));
    std::memcpy(&result, &address, sizeof(result));
    return result;
}
}

int main(int argc, char** argv) {
    try {
        require(argc == 2, "DLL path required");
        require(GetModuleHandleW(L"jvm.dll") == nullptr, "fixture must not have a JVM");
        for (const auto* automatic : {L"0", L"1"}) {
            SetEnvironmentVariableW(L"OPENDRIP_AUTOSTART", automatic);
            const auto library = LoadLibraryA(argv[1]);
            require(library != nullptr, "DLL load failed");
            const auto get = entry<decltype(&opendrip_bootstrap_get_status)>(library, "opendrip_bootstrap_get_status");
            const auto start = entry<decltype(&opendrip_bootstrap_start)>(library, "opendrip_bootstrap_start");
            OpenDripBootstrapStatusV1 status{};
            require(get(nullptr) == OPENDRIP_INVALID_ARGUMENT && get(&status) == OPENDRIP_INVALID_ARGUMENT,
                "invalid status arguments accepted");
            status.size = sizeof(status);
            if (automatic[0] == L'0') {
                require(get(&status) == OPENDRIP_OK && status.phase == OPENDRIP_BOOTSTRAP_DISABLED,
                    "explicit host opt-out ignored");
                require(start() == OPENDRIP_OK, "explicit bootstrap failed to queue");
            }
            for (int attempt = 0; attempt < 2; ++attempt) {
                const auto deadline = GetTickCount64() + 2000;
                do {
                    require(get(&status) == OPENDRIP_OK, "status failed");
                    if (status.phase == OPENDRIP_BOOTSTRAP_FAILED) break;
                    require(GetTickCount64() < deadline, "no-VM bootstrap did not finish");
                    Sleep(1);
                } while (true);
                require(status.result == OPENDRIP_NOT_STARTED && status.version == -1 && status.win32_error != 0,
                    "missing JVM was reported ready");
                if (attempt == 0) require(start() == OPENDRIP_OK, "failed bootstrap could not retry");
            }
            FreeLibrary(library);
            // Allow the worker to finish its atomic release-and-exit before reloading.
            Sleep(20);
        }
        // The loader may release its handle immediately, before the worker runs.
        for (int attempt = 0; attempt < 32; ++attempt) {
            const auto library = LoadLibraryA(argv[1]);
            require(library != nullptr, "repeated DLL load failed");
            FreeLibrary(library);
            Sleep(5);
        }
        Sleep(50);
        std::cout << "bootstrap: opt-out, missing VM, retry and immediate loader release passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
