#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace opendrip {

struct HudGlyphMetric {
    std::int32_t x, y, width, height, x_offset, y_offset, advance, padding;
};

struct alignas(16) HudGlyphInput {
    std::array<float, 2> position;
    float pen, y_offset;
    std::array<float, 4> rgba;
    float size;
    std::uint32_t glyph, style;
    float wave;
    std::int32_t linear;
    float thickness;
    std::array<float, 2> padding;
};

static_assert(sizeof(HudGlyphMetric) == 32);
static_assert(sizeof(HudGlyphInput) == 64);
static_assert(offsetof(HudGlyphInput, rgba) == 16);
static_assert(offsetof(HudGlyphInput, glyph) == 36);
static_assert(offsetof(HudGlyphInput, style) == 40);
static_assert(offsetof(HudGlyphInput, linear) == 48);

inline constexpr std::uint32_t hud_glyph_group_size = 64;
inline constexpr std::size_t hud_glyph_output_size = 128;
inline constexpr std::array<std::uint16_t, 6> hud_glyph_indices{3, 1, 0, 3, 2, 1};

inline constexpr char hud_glyph_compute[] = R"glsl(#version 430 core
layout(local_size_x = 64) in;

struct GlyphMetric {
    int x, y, width, height, xOffset, yOffset, advance, padding;
};
struct GlyphInput {
    vec2 position;
    float pen, yOffset;
    vec4 rgba;
    float size;
    uint glyph, style;
    float wave;
    int linear;
    float thickness;
    vec2 padding;
};
struct GlyphOutput {
    mat4 transform;
    vec2 uv[4];
    vec4 rgba;
    int linear;
    float thickness, wave, fontHeight;
};
layout(std430, binding = 0) readonly buffer Metrics { GlyphMetric metrics[]; };
layout(std430, binding = 1) readonly buffer Inputs { GlyphInput glyphs[]; };
layout(std430, binding = 2) writeonly buffer Outputs { GlyphOutput placed[]; };

uniform int glyphCount;
uniform float fontPadding, fontHeight, fontImageSize, imageWidth, imageHeight;

mat4 translation(vec2 offset) {
    mat4 result = mat4(1.0);
    result[3].xy = offset;
    return result;
}

mat4 scaling(vec2 extent) {
    mat4 result = mat4(1.0);
    result[0].x = extent.x;
    result[1].y = extent.y;
    return result;
}

void main() {
    uint index = gl_GlobalInvocationID.x;
    // The incomplete final workgroup has no glyph records after glyphCount.
    if (index >= uint(glyphCount)) {
        return;
    }
    GlyphInput inputGlyph = glyphs[index];
    GlyphMetric metric = metrics[inputGlyph.glyph];
    float scale = inputGlyph.size / fontImageSize;
    vec2 bearing = vec2(metric.xOffset + inputGlyph.pen,
                        metric.yOffset - 2.0 * fontPadding + inputGlyph.yOffset);
    placed[index].transform = translation(inputGlyph.position) * scaling(vec2(scale)) *
                              translation(bearing) * scaling(vec2(metric.width, metric.height));
    vec2 lower = vec2(metric.x / imageWidth, metric.y / imageHeight);
    vec2 upper = lower + vec2(metric.width / imageWidth, metric.height / imageHeight);
    placed[index].uv[0] = vec2(upper.x, lower.y);
    placed[index].uv[1] = upper;
    placed[index].uv[2] = vec2(lower.x, upper.y);
    placed[index].uv[3] = lower;
    placed[index].rgba = inputGlyph.rgba;
    placed[index].linear = inputGlyph.linear;
    placed[index].thickness = inputGlyph.thickness;
    placed[index].wave = inputGlyph.wave;
    placed[index].fontHeight = fontHeight;
}
)glsl";

inline constexpr char hud_glyph_vertex[] = R"glsl(#version 430 core
struct GlyphOutput {
    mat4 transform;
    vec2 uv[4];
    vec4 rgba;
    int linear;
    float thickness, wave, fontHeight;
};
layout(std430, binding = 2) readonly buffer Outputs { GlyphOutput placed[]; };

uniform mat4 projection;
uniform float scale;
uniform int baseInstance;
out vec2 uv;
out vec3 tint;
flat out vec2 style;
flat out float wave;
flat out float line_height;

const vec2 corners[4] = vec2[](vec2(1.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0), vec2(0.0, 0.0));

void main() {
    GlyphOutput glyph = placed[baseInstance + gl_InstanceID];
    if (glyph.rgba.a == 0.0) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    vec4 position = glyph.transform * vec4(corners[gl_VertexID], 0.0, 1.0);
    position.xy *= scale;
    gl_Position = projection * position;
    gl_Position.z += 0.005;
    uv = glyph.uv[gl_VertexID];
    tint = glyph.rgba.rgb;
    style = vec2(float(glyph.linear), glyph.thickness);
    wave = glyph.wave;
    line_height = glyph.fontHeight;
}
)glsl";

inline constexpr char hud_font_immediate_vertex[] = R"glsl(#version 330 core
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 atlas_uv;
layout(location = 2) in vec3 vertex_rgb;
layout(location = 3) in vec2 coverage_style;
layout(location = 4) in float wave_offset;
uniform mat4 projection;
uniform float scale;
uniform vec2 translation;
uniform float glyph_scale;
// Cached text uses one style per draw. Streamed icons and the compute
// fallback still supply per-vertex styles and phases.
uniform vec4 cached_style;
out vec2 uv;
out vec3 tint;
flat out vec2 style;
flat out float wave;
flat out float line_height;
void main() {
    vec4 placed = vec4(position * glyph_scale + translation, 0.0, 1.0);
    gl_Position = projection * vec4(placed.xy * scale, 0.0, 1.0);
    uv = atlas_uv;
    tint = vertex_rgb;
    style = cached_style.w != 0.0 ? cached_style.xy : coverage_style;
    wave = cached_style.w != 0.0 ? cached_style.z : wave_offset;
    line_height = 155.0;
}
)glsl";

inline constexpr char hud_font_fragment[] = R"glsl(#version 330 core
in vec2 uv;
in vec3 tint;
flat in vec2 style;
flat in float wave;
flat in float line_height;
uniform sampler2D atlas;
uniform bool multichannel_atlas;
uniform bool shadow;
uniform float minimum_alpha;
uniform vec3 wave_base_color;
layout(location = 0) out vec4 color;

float coverage(vec2 coordinate, vec2 atlas_size) {
    vec3 sample_distance = texture(atlas, coordinate).rgb;
    float distance = sample_distance.r;
    if (multichannel_atlas) {
        distance = max(min(sample_distance.r, sample_distance.g),
                       min(max(sample_distance.r, sample_distance.g), sample_distance.b));
    }
    if (style.x != 0.0) {
        vec2 unit_range = vec2(26.0) / atlas_size;
        float scale = max(0.5 * dot(unit_range, 1.0 / fwidth(coordinate)), 1.0);
        return clamp(scale * (distance - 0.5 + style.y) + 0.5, 0.0, 1.0);
    }
    distance += style.y;
    float edge = (64.0 / atlas_size.x) * fwidth(distance - 0.5);
    return smoothstep(0.2 - edge, 0.7 + edge, distance);
}

void main() {
    vec2 atlas_size = vec2(textureSize(atlas, 0));
    float alpha = coverage(uv, atlas_size);
    vec3 rgb = tint;
    if (wave > 0.0) {
        float phase = gl_FragCoord.y * 150.0 / line_height * 0.025 + wave;
        rgb = mix(rgb, wave_base_color, 0.3 - 0.3 * sin(phase));
    }
    color = vec4(rgb * alpha, alpha);
    if (shadow) {
        float dark = 0.75 * coverage(uv - vec2(7.5) / atlas_size, atlas_size);
        color = mix(vec4(0.0, 0.0, 0.0, dark), color, alpha);
    }
    if (color.a <= minimum_alpha) {
        discard;
    }
}
)glsl";

} // namespace opendrip
