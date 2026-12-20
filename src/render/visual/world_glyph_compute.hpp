#pragma once

namespace opendrip {

// Shared world-glyph compute, reconstructed from the two captures at 0x3977b1.
inline constexpr char world_glyph_compute[] = R"glsl(#version 430 core
layout(local_size_x = 64) in;

// The storage array strides are 32, 112, and 128 bytes, respectively.
struct GlyphMetrics {
    int x, y, width, height;
    int x_offset, y_offset, advance, padding;
};

struct GlyphInput {
    vec4 position, previous_position;
    vec2 position_offset;
    float x_offset, y_offset;
    vec4 color;
    float size;
    uint glyph, mask;
    float wave;
    int linear_filtering;
    float thickness;
    int scoreboard;
    float height;
    int sneaking, scale_distance;
    float padding_1, padding_2;
};

struct GlyphOutput {
    mat4 transform;
    vec2 uv[4];
    vec4 color;
    int linear_filtering;
    float thickness, wave, font_height;
};

layout(std430, binding = 0) readonly buffer MetricsBuffer { GlyphMetrics metrics[]; };
layout(std430, binding = 3) readonly buffer InputBuffer { GlyphInput glyphs[]; };
layout(std430, binding = 2) writeonly buffer OutputBuffer { GlyphOutput placed[]; };

uniform vec4 frustum1, frustum2, frustum3, frustum4, frustum5, frustum6;
uniform vec2 cameraPitch, cameraYaw;
uniform float partialTick, eyeHeight, prevEyeHeight;
uniform float fontPadding, fontHeight, fontImageSize, imageWidth, imageHeight;
uniform int protocolVersion, glyphCount;

mat4 translation(vec3 offset) {
    mat4 result = mat4(1.0);
    result[3].xyz = offset;
    return result;
}

mat4 scaling(vec3 scale) {
    mat4 result = mat4(1.0);
    result[0][0] = scale.x;
    result[1][1] = scale.y;
    result[2][2] = scale.z;
    return result;
}

// The captured rotations use clockwise angles around each axis.
mat4 rotation_x(float degrees) {
    float angle = degrees * (acos(-1.0) / 180.0);
    float cosine = cos(angle);
    float sine = sin(angle);
    return mat4(1, 0, 0, 0,
                0, cosine, -sine, 0,
                0, sine, cosine, 0,
                0, 0, 0, 1);
}

mat4 rotation_y(float degrees) {
    float angle = degrees * (acos(-1.0) / 180.0);
    float cosine = cos(angle);
    float sine = sin(angle);
    return mat4(cosine, 0, sine, 0,
                0, 1, 0, 0,
                -sine, 0, cosine, 0,
                0, 0, 0, 1);
}

mat4 billboard(GlyphInput glyph, vec3 anchor) {
    float distance_squared = dot(anchor, anchor);
    mat4 transform = translation(anchor);
    if (glyph.scoreboard == 1 && distance_squared < 100.0) {
        transform *= translation(vec3(0.0, 0.2760000345, 0.0));
    }
    if (glyph.height > 0.0) {
        transform *= translation(vec3(0.0, glyph.height + 0.5 - 0.25 * glyph.sneaking, 0.0));
    }
    float yaw = cameraYaw.x + (cameraYaw.y - cameraYaw.x) * partialTick;
    float pitch = -cameraPitch.x - (cameraPitch.y - cameraPitch.x) * partialTick;
    transform = transform * rotation_y(yaw) * rotation_x(pitch) * scaling(vec3(-0.025));
    if (glyph.scale_distance == 0 && distance_squared > 56.25) {
        transform *= scaling(vec3(sqrt(distance_squared) / 7.5));
    }
    return transform;
}

bool outside_frustum(vec4 anchor) {
    return dot(anchor, frustum1) <= -2.0 || dot(anchor, frustum2) <= -2.0 ||
           dot(anchor, frustum3) <= -2.0 || dot(anchor, frustum4) <= -2.0 ||
           dot(anchor, frustum5) <= -2.0 || dot(anchor, frustum6) <= -2.0;
}

void main() {
    uint index = gl_GlobalInvocationID.x;
    if (index >= uint(glyphCount)) {
        return;
    }

    GlyphInput glyph = glyphs[index];
    vec3 anchor = glyph.previous_position.xyz + (glyph.position.xyz - glyph.previous_position.xyz) * partialTick;
    if (protocolVersion > 25) {
        anchor.y -= prevEyeHeight + (eyeHeight - prevEyeHeight) * partialTick;
    }
    if (glyph.sneaking == 1) {
        anchor.y -= 0.125;
    }
    if (outside_frustum(vec4(anchor, 1.0))) {
        placed[index].color = vec4(0.0);
        return;
    }

    GlyphMetrics metric = metrics[glyph.glyph];
    float scale = glyph.size / fontImageSize;
    vec2 offset = vec2(glyph.position_offset.x, glyph.position_offset.y + 1.0);
    vec2 glyph_offset = vec2(metric.x_offset + glyph.x_offset,
                             metric.y_offset - 2.0 * fontPadding + glyph.y_offset);
    placed[index].transform = billboard(glyph, anchor) * translation(vec3(offset, 0.0)) *
                              scaling(vec3(scale, scale, 1.0)) * translation(vec3(glyph_offset, 0.0)) *
                              scaling(vec3(metric.width, metric.height, 1.0));
    placed[index].color = glyph.color;
    placed[index].linear_filtering = glyph.linear_filtering;
    placed[index].thickness = glyph.thickness;
    placed[index].wave = glyph.wave;
    placed[index].font_height = fontHeight;

    vec2 image_size = vec2(imageWidth, imageHeight);
    vec2 uv_origin = vec2(metric.x, metric.y) / image_size;
    vec2 uv_extent = vec2(metric.width, metric.height) / image_size;
    placed[index].uv[0] = uv_origin + vec2(uv_extent.x, 0.0);
    placed[index].uv[1] = uv_origin + uv_extent;
    placed[index].uv[2] = uv_origin + vec2(0.0, uv_extent.y);
    placed[index].uv[3] = uv_origin;
}
)glsl";

inline constexpr char world_glyph_vertex[] = R"glsl(#version 430 core
layout(location = 0) in vec2 local_xy;
layout(location = 1) in uint glyph_index;

struct GlyphOutput {
    mat4 transform;
    vec2 uv[4];
    vec4 color;
    int linear_filtering;
    float thickness, wave, font_height;
};

layout(std430, binding = 2) readonly buffer OutputBuffer { GlyphOutput placed[]; };

uniform mat4 projection, model_view;
uniform bool draw_icons, draw_shadow;
uniform int baseInstance;

out vec2 uv;
out vec2 vertexCoord;
out vec4 rgba;
flat out float glint;
flat out float shadow_enabled;
flat out float thickness;
flat out int linear_filtering;

const vec2 unit_vertices[4] = vec2[4](vec2(1, 0), vec2(1, 1), vec2(0, 1), vec2(0, 0));

void main() {
    uint index = draw_icons ? glyph_index : uint(baseInstance + gl_InstanceID);
    rgba = placed[index].color;
    if (rgba.a == 0.0) {
        gl_Position = vec4(2, 2, 2, 1);
        return;
    }
    thickness = placed[index].thickness;
    linear_filtering = placed[index].linear_filtering;

    vec2 vertex;
    float depth_bias;
    if (draw_icons) {
        vertex = local_xy;
        int corner = local_xy.x > 0.5 ? (local_xy.y > 0.5 ? 1 : 0) : (local_xy.y > 0.5 ? 2 : 3);
        uv = placed[index].uv[corner];
        depth_bias = placed[index].thickness;
        glint = placed[index].wave;
        shadow_enabled = 0.0;
    } else {
        vertex = unit_vertices[gl_VertexID];
        uv = placed[index].uv[gl_VertexID];
        depth_bias = 0.005;
        glint = -1.0;
        shadow_enabled = draw_shadow ? 1.0 : 0.0;
    }

    // The glint samples the icon's own unit quad, not the atlas rectangle.
    vertexCoord = vertex;
    gl_Position = projection * model_view * placed[index].transform * vec4(vertex, 0.0, 1.0);
    gl_Position.z += depth_bias;
}
)glsl";

}
