#pragma once

namespace opendrip {

inline constexpr char dual_filter_fragment[] = R"glsl(#version 330 core
in vec2 mask_uv;
uniform sampler2D scene;
uniform float scale;
uniform float level;
uniform bool expanded_kernel;
layout(location = 0) out vec4 color;
void main() {
    vec2 delta = (scale / vec2(textureSize(scene, 0))) * pow(2.0, level);
    vec2 dx = vec2(delta.x, 0.0);
    vec2 dy = vec2(0.0, delta.y);
    if (expanded_kernel) {
        vec4 axis = texture(scene, mask_uv + 2.0 * dx) + texture(scene, mask_uv - 2.0 * dx) +
                    texture(scene, mask_uv + 2.0 * dy) + texture(scene, mask_uv - 2.0 * dy);
        color = (axis + 2.0 * texture(scene, mask_uv + (dx + dy)) +
                 2.0 * texture(scene, mask_uv + (-dx + dy)) +
                 2.0 * texture(scene, mask_uv + (dx - dy)) +
                 2.0 * texture(scene, mask_uv + (-dx - dy))) / 12.0;
    } else {
        color = (4.0 * texture(scene, mask_uv) + texture(scene, mask_uv + dx) +
                 texture(scene, mask_uv - dx) + texture(scene, mask_uv + dy) +
                 texture(scene, mask_uv - dy)) / 8.0;
    }
}
)glsl";

}
