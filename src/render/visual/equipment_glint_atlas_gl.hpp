#pragma once

#include "original_font_atlas.hpp"
#include "shared_atlas_gl.hpp"
#include "world_glyph_glint.hpp"

namespace opendrip {

struct EquipmentGlintAtlasSource {
    static constexpr auto width = world_glyph_glint_width;
    static constexpr auto height = world_glyph_glint_height;

    struct Pixels {
        const std::uint8_t* pointer = nullptr;
        std::size_t count = 0;

        bool empty() const noexcept { return count == 0; }
        const std::uint8_t* data() const noexcept { return pointer; }
    };

    static Pixels pixels() {
        const auto& external = original_glint_font_atlas();
        if (external.valid() && external.width == width && external.height == height) {
            return {external.rgba.data(), external.rgba.size()};
        }
        return {world_glyph_glint_pixels.data(), world_glyph_glint_pixels.size()};
    }

    static void upload(TextureUnpack::BindBuffer bind_buffer, const void* pixels) {
        const TextureUnpack unpack(bind_buffer, width, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    }
};

using EquipmentGlintAtlas = SharedAtlasTexture<EquipmentGlintAtlasSource>;

} // namespace opendrip
