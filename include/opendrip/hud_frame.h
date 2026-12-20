#ifndef OPENDRIP_HUD_FRAME_H
#define OPENDRIP_HUD_FRAME_H

#include <opendrip/hud.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum OpenDripHudLayer {
    OPENDRIP_HUD_PRESENT,
    OPENDRIP_HUD_ROWS,
    OPENDRIP_HUD_ELEMENTS,
    OPENDRIP_HUD_FOREGROUND,
    OPENDRIP_HUD_COMBINED,
    OPENDRIP_HUD_BLUR_SOURCE,
    OPENDRIP_HUD_BLUR,
    OPENDRIP_HUD_SCENE_EFFECT,
} OpenDripHudLayer;

typedef enum OpenDripHudFrameAction {
    OPENDRIP_HUD_CLEAR_LAYER,
    OPENDRIP_HUD_DRAW_STAGE,
    OPENDRIP_HUD_DRAW_TEXT,
    OPENDRIP_HUD_BLEND_LAYER,
    OPENDRIP_HUD_FILTER_LAYER,
    OPENDRIP_HUD_CAPTURE_SCENE_EFFECT,
} OpenDripHudFrameAction;

typedef struct OpenDripHudFrameCommand {
    OpenDripHudFrameAction action;
    OpenDripHudLayer destination;
    OpenDripHudLayer source;  // Blend and filter commands.
    uint8_t straight_alpha;  // Blend command uses SRC_ALPHA when set, ONE otherwise.
} OpenDripHudFrameCommand;

typedef struct OpenDripHudFrameState {
    uint64_t last_rows_ms;
    uint64_t last_combined_ms;
    uint64_t last_elements_ms;
    uintptr_t display;
    int32_t refresh_hz;
} OpenDripHudFrameState;

typedef struct OpenDripHudFrameV1 {
    uint32_t size;
    uint64_t time_ms;
    int32_t viewport_width;
    int32_t viewport_height;
    int32_t mode;
    uint8_t effects;
    uint8_t phase16;
} OpenDripHudFrameV1;

typedef struct OpenDripHudFrameTargetV1 {
    uint32_t size;
    void* context;
    int (*execute)(void* context, const OpenDripHudFrameCommand* command);
    uintptr_t (*current_display)(void* context);
    int32_t (*display_refresh_hz)(void* context, uintptr_t display);
} OpenDripHudFrameTargetV1;

// Start with zero-initialized state and use a monotonic millisecond clock.
// Keep one state per set of cached layers. Callbacks borrow parameters for the
// call and report success with nonzero. Display callbacks are optional as a pair.
// A new nonzero display is cached when observed. A nonpositive reported rate
// keeps the last usable rate or the initial 320 Hz when no rate is known.
// Stages use ROWS, ELEMENTS and COMBINED for slots 0x68, 0x58 and 0x60.
// The filter command uses two passes at scale 1.33. Capture clears the scene
// effect layer when the host has no applicable source.
OPENDRIP_API int opendrip_hud_compose_frame(OpenDripHudFrameState* state, const OpenDripHudFrameV1* frame,
                                           const OpenDripHudFrameTargetV1* target);

typedef struct OpenDripHudGlFrameV1 {
    uint32_t size;
    uint64_t time_ms;
    int32_t mode;
    uint8_t effects;
    void* context;
    int (*draw_stage)(void* context, OpenDripHudLayer layer);
    int (*draw_text)(void* context, OpenDripHudLayer layer);
    int (*draw_scene_effect)(void* context);
} OpenDripHudGlFrameV1;

// Draw callbacks are optional. Each receives the same cached framebuffer for
// reads and draws, with its half-size viewport. Fixed-function alpha testing
// is paused for the frame in compatibility contexts. The scene effect target
// starts cleared and has a stencil attachment. Keep the context current and
// restore state changed in a callback. Return nonzero on success. Do not
// reenter or destroy the renderer.
OPENDRIP_API int opendrip_hud_gl_draw_frame(OpenDripHudGl* renderer, const OpenDripHudGlFrameV1* frame);

// Uses the native scene effect when a texture query is supplied. The query is
// called with frame->context on the mode-0 HUD refresh, with the WGL context
// current. Return a positive, sampleable GL_TEXTURE_2D name, or a nonpositive
// value to clear the effect. Keep bindings and state unchanged during the
// query. A null query uses the V1 draw_scene_effect path.
OPENDRIP_API int opendrip_hud_gl_draw_frame_with_scene(OpenDripHudGl* renderer, const OpenDripHudGlFrameV1* frame,
                                                     int32_t (*query_scene_texture)(void* context));

#ifdef __cplusplus
}
#endif

#endif
