#ifndef OPENDRIP_BOOTSTRAP_H
#define OPENDRIP_BOOTSTRAP_H

#include <opendrip/client.h>

#ifdef __cplusplus
extern "C" {
#endif

enum OpenDripBootstrapPhase {
    OPENDRIP_BOOTSTRAP_DISABLED = 0,
    OPENDRIP_BOOTSTRAP_STARTING = 1,
    OPENDRIP_BOOTSTRAP_WAITING_FOR_HOST = 2,
    OPENDRIP_BOOTSTRAP_READY = 3,
    OPENDRIP_BOOTSTRAP_FAILED = 4
};

typedef struct OpenDripBootstrapStatusV1 {
    uint32_t size;
    int32_t phase;
    int32_t result;
    int32_t version;
    uint32_t win32_error;
} OpenDripBootstrapStatusV1;

// LoadLibrary starts the worker automatically. OPENDRIP_AUTOSTART=0 opts out
// for explicit native hosts. This entry also retries a failed/disabled bootstrap.
// It never waits for the worker; it needs no VM, version or JNI environment.
OPENDRIP_API int opendrip_bootstrap_start(void);

// READY describes completion of startup, not the subsequent JVM stop state.
OPENDRIP_API int opendrip_bootstrap_get_status(OpenDripBootstrapStatusV1* status);

#ifdef __cplusplus
}
#endif

#endif
