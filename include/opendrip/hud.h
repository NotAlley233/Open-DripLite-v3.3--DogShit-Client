#ifndef OPENDRIP_HUD_H
#define OPENDRIP_HUD_H

#include <stddef.h>
#include <opendrip/client.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OpenDripHudRow {
    float x;
    float y;
    float width;
    float height;
    float radius;
    uint8_t all_corners;
    uint8_t ordinary_mask;
    uint8_t post_color;
} OpenDripHudRow;

typedef struct OpenDripHudMaskV1 {
    uint32_t size;
    uint8_t variant;
    float viewport_width;
    float viewport_height;
    const OpenDripHudRow* rows;
    size_t row_count;
    double model_view[16];
} OpenDripHudMaskV1;

// One instance contains 31 consecutive floats in vertex attribute order.
typedef struct OpenDripHudRectangles {
    const float* instances;
    size_t byte_count;
    size_t instance_count;
    const double* model_view;
    uint32_t buffer_target;
    uint32_t primitive;
    uint32_t index_count;
    uint32_t index_type;
} OpenDripHudRectangles;

typedef struct OpenDripHudMaskTargetV1 {
    uint32_t size;
    void* context;
    int (*enable_blend)(void* context);
    int (*blend_function)(void* context, uint32_t source, uint32_t destination);
    int (*submit_rectangles)(void* context, const OpenDripHudRectangles* rectangles);
} OpenDripHudMaskTargetV1;

// The target supplies the current framebuffer and projection. Matrices are
// column-major and both the input and the batch are borrowed for this call.
// Callbacks return nonzero on success and must not throw or modify the input.
// On success, blending is enabled with ONE, ONE_MINUS_SRC_ALPHA.
OPENDRIP_API int opendrip_draw_hud_mask(const OpenDripHudMaskV1* mask,
                                       const OpenDripHudMaskTargetV1* target);

typedef struct OpenDripHudColor {
    float red;
    float green;
    float blue;
    float alpha;
} OpenDripHudColor;

// colors has one entry per row. Only rows with post_color set are submitted.
// RGBA values are copied directly into the rectangle attributes. The caller
// sets blending. Of the target callbacks, only submit_rectangles is required.
OPENDRIP_API int opendrip_draw_hud_post_colors(const OpenDripHudMaskV1* mask,
                                              const OpenDripHudColor* colors,
                                              const OpenDripHudMaskTargetV1* target);

typedef struct OpenDripHudGl OpenDripHudGl;

// A GL renderer owns resources in the current WGL context. Draw and destroy
// with that same context current. Draw uses the caller's framebuffer and
// viewport and preserves GL bindings and blend factors across the pass.
OPENDRIP_API OpenDripHudGl* opendrip_hud_gl_create(void);
OPENDRIP_API int opendrip_hud_gl_draw_mask(OpenDripHudGl* renderer, const OpenDripHudMaskV1* mask,
                                          const double projection[16]);
// Builds an offscreen mask and composites the HUD tint into the active draw
// framebuffer's viewport. mode and effects select the background alpha.
OPENDRIP_API int opendrip_hud_gl_draw_background(OpenDripHudGl* renderer, const OpenDripHudMaskV1* mask,
                                                const double projection[16], int32_t mode, uint8_t effects);
// Filters a sampleable GL_TEXTURE_2D in the current context and composites it
// into the active draw framebuffer's viewport. Use premultiplied RGBA. The
// source texture uses its own filtering and wrap parameters. The standalone
// wrapper derives its working raster size from half the current viewport, then
// stores 0.75-scaled filter targets (floor(width * 0.75) x floor(height * 0.75)).
// Passes is in [0, 128] and scale is finite and nonnegative. Zero passes is a no-op.
OPENDRIP_API int opendrip_hud_gl_draw_blur(OpenDripHudGl* renderer, uint32_t scene_texture,
                                          int32_t passes, float scale);
// Draws the post-color rows into the active framebuffer after background and
// text. Uses ONE, ONE_MINUS_SRC_ALPHA and restores the caller's GL state.
OPENDRIP_API int opendrip_hud_gl_draw_post_colors(OpenDripHudGl* renderer, const OpenDripHudMaskV1* mask,
                                                 const OpenDripHudColor* colors, const double projection[16]);
OPENDRIP_API int opendrip_hud_gl_destroy(OpenDripHudGl* renderer);

#ifdef __cplusplus
}
#endif

#endif
