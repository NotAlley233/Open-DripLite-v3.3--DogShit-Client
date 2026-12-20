#ifndef OPENDRIP_HUD_LIST_H
#define OPENDRIP_HUD_LIST_H

#include <opendrip/hud.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OpenDripHudModule {
    uint32_t id;
    int32_t category;
    uint64_t transition_ms;
    uint8_t enabled;
    uint8_t listed;
    const char* name;
    const char* alternate_name;
    const char* suffix;
    const char* key;
    uint32_t name_argb;
    uint32_t detail_argb;
} OpenDripHudModule;

typedef struct OpenDripHudListV1 {
    uint32_t size;
    uint32_t hidden_categories;
    uint64_t frame_ms;
    float anchor_x;
    float font_scale;
    uint32_t default_name_argb;
    uint8_t rounded;
    uint8_t alternate;
    uint8_t show_suffix;
    uint8_t show_keys;
    const OpenDripHudModule* modules;
    size_t module_count;
} OpenDripHudListV1;

typedef struct OpenDripHudListFontV1 {
    uint32_t size;
    void* context;
    float (*width)(void* context, const char* text, float size);
    float (*line_height)(void* context, float size);
} OpenDripHudListFontV1;

typedef struct OpenDripHudText {
    const char* text;
    float x;
    float y;
    float size;
    uint32_t argb;
} OpenDripHudText;

typedef struct OpenDripHudListRow {
    OpenDripHudRow mask;
    uint32_t module_id;
    OpenDripHudText text[3];
    size_t text_count;
} OpenDripHudListRow;

typedef struct OpenDripHudListExtent {
    size_t row_count;
    float height;
    float compared_width;
} OpenDripHudListExtent;

// The caller supplies one output slot per input module. Label strings are
// NUL-terminated and remain borrowed until the rows have been consumed.
// Width must return a finite value. Font callbacks must not mutate this input.
OPENDRIP_API int opendrip_build_hud_list(const OpenDripHudListV1* list, const OpenDripHudListFontV1* font,
                                        OpenDripHudListRow* rows, size_t capacity, OpenDripHudListExtent* extent);

#ifdef __cplusplus
}
#endif

#endif
