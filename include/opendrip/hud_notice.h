#ifndef OPENDRIP_HUD_NOTICE_H
#define OPENDRIP_HUD_NOTICE_H

#include <opendrip/hud_list.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OpenDripHudNoticeEventV1 {
    uint32_t size;
    const char* title;
    const char* message;
    uint32_t kind;
    uint8_t glyph;
    uint8_t lowercase;
} OpenDripHudNoticeEventV1;

typedef struct OpenDripHudStatusV1 {
    uint32_t size;
    uint32_t state;
    const char* initial_message;
    const char* red_message;
    const char* yellow_message;
    const char* accent_message;
} OpenDripHudStatusV1;

typedef struct OpenDripHudNotice {
    const char* title;
    const char* message;
    uint64_t animation_started_ms;
    uint64_t countdown_started_ms;
    uint64_t duration_ms;
    float message_width;
    float glyph_width;
    uint32_t kind;
    uint8_t glyph;
    uint8_t expiring;
} OpenDripHudNotice;

typedef struct OpenDripHudNoticesV1 {
    uint32_t size;
    uint64_t frame_ms;
    float viewport_width;
    float viewport_height;
    float line_height;
    OpenDripHudColor accent;
    OpenDripHudNotice* notices;
    size_t notice_count;
} OpenDripHudNoticesV1;

typedef struct OpenDripHudNoticeRows {
    OpenDripHudRow background;
    OpenDripHudRow progress;
    OpenDripHudColor progress_color;
    OpenDripHudText title;
    OpenDripHudText message;
    uint8_t glyph;
} OpenDripHudNoticeRows;

// Input is oldest first. The title and message are optional. An absent
// message contributes zero width and preserves its glyph and timing state.
// Output is newest first and borrows the text pointers. Supply one output slot
// per input. Dimensions are in HUD coordinates. Measure message and glyph
// widths at sizes 7 and 8 respectively, and line_height at size 7.
// A space (0x20) suppresses glyph measurement. Each output glyph uses size 8,
// baseline offset 0.5 and spacing 3. kind is an original notice category ID.
// The category and accent select RGB. The progress bar is opaque.
// During the exit window, the first expired frame updates expiring and
// animation_started_ms. A zero duration has no countdown curve: at and after
// countdown_started_ms it is treated as fully elapsed and the progress strip
// keeps its 2.5-unit minimum width. The caller owns queue insertion and removal.
OPENDRIP_API int opendrip_build_hud_notices(const OpenDripHudNoticesV1* input, OpenDripHudNoticeRows* rows,
                                           size_t capacity, size_t* count);

#ifdef __cplusplus
}
#endif

#endif
