#ifndef OPENDRIP_CONTROL_H
#define OPENDRIP_CONTROL_H

#include <opendrip/jvm.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OpenDripControlStateV1 {
    uint32_t size;
    int32_t version;
    uint64_t session;
    uint64_t revision;
    OpenDripJvmHudSettingsV1 hud;
    uint8_t hud_enabled;
} OpenDripControlStateV1;

#define OPENDRIP_CONTROL_MAX_FIELDS 128
typedef struct OpenDripControlValueV1 {
    uint32_t field;
    uint8_t known;
    double value;
} OpenDripControlValueV1;
typedef struct OpenDripControlFieldsV1 {
    uint32_t size;
    OpenDripControlStateV1 state;
    uint32_t count;
    OpenDripControlValueV1 values[OPENDRIP_CONTROL_MAX_FIELDS];
} OpenDripControlFieldsV1;

// Snapshots and patches serialize with complete HUD settings submissions.
// The session identifies a successful JVM start and changes on every restart.
OPENDRIP_API int opendrip_jvm_get_control_state(OpenDripControlStateV1* state);
OPENDRIP_API int opendrip_jvm_patch_show_fps(int32_t version, uint64_t session, uint8_t enabled,
                                         OpenDripControlStateV1* applied);
OPENDRIP_API int opendrip_jvm_get_control_fields(OpenDripControlFieldsV1* fields);
OPENDRIP_API int opendrip_jvm_patch_control_field(int32_t version, uint64_t session, uint32_t field, double value,
                                               OpenDripControlFieldsV1* applied);

// JVM start opens the local pipe automatically. These allow an explicit retry
// and shutdown. Stop the pipe outside a JVM callback; it joins the worker.
// As with the LWJGL proxy, starting the pipe retains the DLL until process exit.
OPENDRIP_API int opendrip_control_start(void);
OPENDRIP_API int opendrip_control_stop(void);

#ifdef __cplusplus
}
#endif

#endif
