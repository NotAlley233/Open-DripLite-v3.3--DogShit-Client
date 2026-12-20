#pragma once

namespace opendrip {

// Immediate and batched world text share the distance-field coverage formula.
inline constexpr char world_glyph_fragment[] = R"glsl(#version 330 core
uniform sampler2D atlas;
uniform sampler2D glint_atlas;
uniform float alpha_minimum;
uniform float glint_time1, glint_time2;
uniform bool use_glint_atlas;
uniform bool textured;
uniform bool draw_icons;
uniform bool equipment_textured;
in vec2 uv;
in vec2 vertexCoord;
in vec4 rgba;
flat in float glint;
flat in float shadow_enabled;
flat in float thickness;
flat in int linear_filtering;
layout(location = 0) out vec4 color;

float glyph_coverage(vec4 atlas_sample, float coverage_range) {
    vec3 rgb = atlas_sample.rgb;
    float signed_distance = max(min(rgb.r, rgb.g), min(max(rgb.r, rgb.g), rgb.b));
    if (linear_filtering == 1) {
        return clamp(coverage_range * (signed_distance - 0.5 + thickness) + 0.5, 0.0, 1.0);
    }
    signed_distance += thickness;
    float width = fwidth(signed_distance - 0.5);
    return smoothstep(0.2 - coverage_range * width, 0.7 + coverage_range * width, signed_distance);
}

void main() {
    if (!textured) {
        color = rgba;
        return;
    }
    if (draw_icons) {
        // program_32/program_33 use texture(text, uv) * fragColor, so the
        // recovered icon RGB multiplies the item/dye tint before premultiply.
        vec4 texel = equipment_textured ? texture(atlas, uv) : vec4(1.0);
        vec4 tint = rgba * texel;
        if (tint.a <= alpha_minimum) {
            discard;
        }
        vec3 rgb = tint.rgb;
        if (glint > 0.0 && use_glint_atlas) {
            const vec3 glint_tint = vec3(0.5, 0.25, 0.8) * 1.33;
            const float first_cosine = cos(-0.872664625997165);
            const float first_sine = sin(-0.872664625997165);
            const mat2 first_rotation = mat2(first_cosine, -first_sine, first_sine, first_cosine);
            const float second_cosine = cos(0.174532925199433);
            const float second_sine = sin(0.174532925199433);
            const mat2 second_rotation = mat2(second_cosine, -second_sine, second_sine, second_cosine);
            vec2 local_coord = vertexCoord / 8.0;
            vec3 first_layer = texture(glint_atlas, first_rotation * local_coord - vec2(glint_time1, 0.0)).rgb * glint_tint;
            vec3 second_layer = texture(glint_atlas, second_rotation * local_coord + vec2(glint_time2, 0.0)).rgb * glint_tint;
            rgb = second_layer * second_layer + (first_layer * first_layer + tint.rgb);
        }
        color = vec4(rgb * tint.a, tint.a);
        return;
    }
    if (glint >= 0.0) {
        if (rgba.a <= 0.1) {
            discard;
        }
        color = rgba;
        if (glint == 0.0 || !use_glint_atlas) {
            return;
        }

        // Equipment glint from both captures at 0x39b369.
        const vec3 tint = vec3(0.5, 0.25, 0.8) * 1.33;
        const float first_cosine = cos(-0.872664625997165);
        const float first_sine = sin(-0.872664625997165);
        const mat2 first_rotation = mat2(first_cosine, -first_sine, first_sine, first_cosine);
        const float second_cosine = cos(0.174532925199433);
        const float second_sine = sin(0.174532925199433);
        const mat2 second_rotation = mat2(second_cosine, -second_sine, second_sine, second_cosine);
        vec2 local_coord = vertexCoord / 8.0;
        vec3 first_layer = texture(glint_atlas, first_rotation * local_coord - vec2(glint_time1, 0.0)).rgb * tint;
        vec3 second_layer = texture(glint_atlas, second_rotation * local_coord + vec2(glint_time2, 0.0)).rgb * tint;
        color.rgb = second_layer * second_layer + (first_layer * first_layer + rgba.rgb);
        return;
    }
    vec2 atlas_size = vec2(textureSize(atlas, 0));
    vec2 unit_range = vec2(26.0) / atlas_size;
    float coverage_range = linear_filtering == 1
        ? max(0.5 * dot(unit_range, vec2(1.0) / fwidth(uv)), 1.0)
        : 64.0 / atlas_size.x;
    float ink = glyph_coverage(texture(atlas, uv), coverage_range);
    color = vec4(rgba.rgb * ink, ink);
    if (shadow_enabled > 0.0) {
        vec2 shadow_offset = vec2(-7.5) / atlas_size;
        float shadow = 0.75 * glyph_coverage(texture(atlas, uv + shadow_offset), coverage_range);
        color = mix(vec4(0.0, 0.0, 0.0, shadow), color, ink);
    }
    if (color.a <= alpha_minimum) {
        discard;
    }
}
)glsl";

}  // namespace opendrip
