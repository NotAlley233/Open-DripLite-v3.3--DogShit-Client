#ifndef OPENDRIP_CLIENT_H
#define OPENDRIP_CLIENT_H

#include <stdint.h>

#if defined(OPENDRIP_EXPORTS)
#define OPENDRIP_API __declspec(dllexport)
#else
#define OPENDRIP_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum OpenDripResult {
    OPENDRIP_OK = 0,
    OPENDRIP_INVALID_ARGUMENT = 1,
    OPENDRIP_ALREADY_STARTED = 2,
    OPENDRIP_NOT_STARTED = 3,
    OPENDRIP_HOST_FAILURE = 4,
    OPENDRIP_WRONG_THREAD = 5,
    OPENDRIP_BUSY = 6
};

// A nonzero result reports success. The write also updates the host's
// settings cache if it has one. A failed write leaves the setting unchanged.
typedef int (*OpenDripReadGamma)(void* host, float* gamma);
typedef int (*OpenDripWriteGamma)(void* host, float gamma);

typedef struct OpenDripHostV1 {
    uint32_t size;
    void* host;
    OpenDripReadGamma read_gamma;
    OpenDripWriteGamma write_gamma;
} OpenDripHostV1;

typedef struct OpenDripFrameV1 {
    uint32_t size;
    int32_t phase;
    double elapsed_seconds;
    int32_t has_player;
    int32_t has_world;
    int32_t has_settings;
    int32_t brightness;
} OpenDripFrameV1;

// Call on the frame thread. The host must keep its settings owner and
// callbacks alive through a successful stop. Callbacks must not throw.
OPENDRIP_API int opendrip_start(const OpenDripHostV1* host);
OPENDRIP_API int opendrip_frame(const OpenDripFrameV1* frame);
OPENDRIP_API int opendrip_stop(void);

#ifdef __cplusplus
}
#endif

#endif
