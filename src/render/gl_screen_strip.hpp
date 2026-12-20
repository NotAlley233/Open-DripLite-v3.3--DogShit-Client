#pragma once

#include <array>
#include <cstdint>

namespace opendrip::screen_strip {

// The shared XY/UV strip used by screen compositing and dual filtering.
inline constexpr std::array<float, 16> vertices{
    -1, 1, 0, 1, 1, 1, 1, 1, 1, -1, 1, 0, -1, -1, 0, 0,
};
inline constexpr std::array<std::uint16_t, 4> indices{0, 1, 3, 2};

inline constexpr char vertex_shader[] = R"glsl(#version 330 core
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 texcoord;
uniform bool reverse_strip_y;
out vec2 mask_uv;
void main() {
    mask_uv = vec2(texcoord.x, reverse_strip_y ? 1.0 - texcoord.y : texcoord.y);
    gl_Position = vec4(position.x, reverse_strip_y ? -position.y : position.y, 0.0, 1.0);
}
)glsl";

}
