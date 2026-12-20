#include <opendrip/bootstrap.h>
#include <opendrip/control.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>
#include <cstring>
#include <initializer_list>

namespace {

// No C++ mutex is acquired from DllMain. The worker owns this module reference
// until FreeLibraryAndExitThread, including when the loading caller releases it.
SRWLOCK status_lock = SRWLOCK_INIT;
std::atomic<int> phase{OPENDRIP_BOOTSTRAP_DISABLED};
int last_result = OPENDRIP_NOT_STARTED;
int detected_version = -1;
DWORD last_error = ERROR_SUCCESS;

void publish(int next_phase, int result, int version, DWORD error = ERROR_SUCCESS) {
    AcquireSRWLockExclusive(&status_lock);
    last_result = result;
    detected_version = version;
    last_error = error;
    phase.store(next_phase);
    ReleaseSRWLockExclusive(&status_lock);
}

int bind_running_host(JavaVM* vm, int& version) {
    for (const int candidate : {OPENDRIP_JVM_1_8_9, OPENDRIP_JVM_1_21_4}) {
        const auto result = opendrip_jvm_start(vm, candidate, 0);
        if (result == OPENDRIP_OK || result == OPENDRIP_ALREADY_STARTED) {
            OpenDripControlStateV1 state{};
            state.size = sizeof(state);
            const auto status = opendrip_jvm_get_control_state(&state);
            if (status != OPENDRIP_OK) return status;
            version = state.version;
            const auto pipe = opendrip_control_start();
            return pipe == OPENDRIP_ALREADY_STARTED ? OPENDRIP_OK : pipe;
        }
        if (result != OPENDRIP_HOST_FAILURE) return result;
    }
    return OPENDRIP_HOST_FAILURE;
}

DWORD WINAPI bootstrap(void* reference) {
    int result = OPENDRIP_HOST_FAILURE;
    int version = -1;
    DWORD error = ERROR_SUCCESS;
    HMODULE jvm = nullptr;
    JavaVM* vm = nullptr;
    bool attached = false;
    try {
        // Only use the VM already loaded in this process. Never create a JVM,
        // load a second jvm.dll, or require Attach/agent loading to be enabled.
        if (!GetModuleHandleExW(0, L"jvm.dll", &jvm)) {
            error = GetLastError();
            result = OPENDRIP_NOT_STARTED;
        } else {
            using GetCreatedVMs = jint (JNICALL*)(JavaVM**, jsize, jsize*);
            const auto address = GetProcAddress(jvm, "JNI_GetCreatedJavaVMs");
            GetCreatedVMs get_vms = nullptr;
            static_assert(sizeof(get_vms) == sizeof(address));
            std::memcpy(&get_vms, &address, sizeof(get_vms));
            jsize count = 0;
            JNIEnv* env = nullptr;
            char thread_name[] = "OpenDrip bootstrap";
            JavaVMAttachArgs args{JNI_VERSION_1_6, thread_name, nullptr};
            if (!get_vms) {
                error = ERROR_PROC_NOT_FOUND;
            } else if (get_vms(&vm, 1, &count) != JNI_OK || count != 1 || !vm) {
                error = ERROR_NOT_READY;
            } else if (vm->AttachCurrentThreadAsDaemon(reinterpret_cast<void**>(&env), &args) != JNI_OK) {
                error = ERROR_NOT_READY;
            } else {
                attached = true;
                publish(OPENDRIP_BOOTSTRAP_WAITING_FOR_HOST, OPENDRIP_BUSY, -1);
                const auto deadline = GetTickCount64() + 30000;
                do {
                    result = bind_running_host(vm, version);
                    if (result == OPENDRIP_OK) break;
                    if (result != OPENDRIP_HOST_FAILURE && result != OPENDRIP_BUSY) break;
                    if (GetTickCount64() >= deadline) {
                        result = OPENDRIP_HOST_FAILURE;
                        error = ERROR_TIMEOUT;
                        break;
                    }
                    Sleep(100);
                } while (true);
            }
        }
    } catch (...) {
        result = OPENDRIP_HOST_FAILURE;
        error = ERROR_UNHANDLED_EXCEPTION;
    }
    if (attached) vm->DetachCurrentThread();
    if (jvm) FreeLibrary(jvm);
    publish(result == OPENDRIP_OK ? OPENDRIP_BOOTSTRAP_READY : OPENDRIP_BOOTSTRAP_FAILED,
            result, version, error);
    FreeLibraryAndExitThread(static_cast<HMODULE>(reference), 0);
}

// This only uses atomics and Kernel32, and does not wait for another thread.
int queue_bootstrap() {
    auto previous = phase.load();
    do {
        if (previous == OPENDRIP_BOOTSTRAP_STARTING || previous == OPENDRIP_BOOTSTRAP_WAITING_FOR_HOST)
            return OPENDRIP_BUSY;
        if (previous == OPENDRIP_BOOTSTRAP_READY) return OPENDRIP_ALREADY_STARTED;
    } while (!phase.compare_exchange_weak(previous, OPENDRIP_BOOTSTRAP_STARTING));

    last_result = OPENDRIP_BUSY;
    detected_version = -1;
    last_error = ERROR_SUCCESS;

    HMODULE reference = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            reinterpret_cast<LPCWSTR>(&opendrip_bootstrap_start), &reference)) {
        last_error = GetLastError();
        last_result = OPENDRIP_HOST_FAILURE;
        phase.store(OPENDRIP_BOOTSTRAP_FAILED);
        return OPENDRIP_HOST_FAILURE;
    }
    const auto thread = CreateThread(nullptr, 0, bootstrap, reference, 0, nullptr);
    if (!thread) {
        last_error = GetLastError();
        last_result = OPENDRIP_HOST_FAILURE;
        phase.store(OPENDRIP_BOOTSTRAP_FAILED);
        FreeLibrary(reference);
        return OPENDRIP_HOST_FAILURE;
    }
    CloseHandle(thread);
    return OPENDRIP_OK;
}

}

int opendrip_bootstrap_start() {
    // Public retries serialize with status readers. DllMain queues directly,
    // before the module has been made available to any caller.
    AcquireSRWLockExclusive(&status_lock);
    const auto result = queue_bootstrap();
    ReleaseSRWLockExclusive(&status_lock);
    return result;
}

int opendrip_bootstrap_get_status(OpenDripBootstrapStatusV1* status) {
    if (!status || status->size != sizeof(*status)) return OPENDRIP_INVALID_ARGUMENT;
    AcquireSRWLockShared(&status_lock);
    const auto current = phase.load();
    *status = {sizeof(*status), current,
        current == OPENDRIP_BOOTSTRAP_STARTING ? OPENDRIP_BUSY : last_result,
        detected_version, last_error};
    ReleaseSRWLockShared(&status_lock);
    return OPENDRIP_OK;
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        wchar_t opt_out[2]{};
        if (GetEnvironmentVariableW(L"OPENDRIP_AUTOSTART", opt_out, 2) != 1 || opt_out[0] != L'0') {
            queue_bootstrap();
        }
    }
    // In particular, never wait for the worker or call JNI during detach.
    return TRUE;
}
