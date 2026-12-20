#pragma once

#include "original_font_atlas.hpp"
#include "shared_atlas_gl.hpp"

namespace opendrip {

// The recovered 768x16 type-2 sheet. Pixels stay in their original RGBA
// order; the equipment shader uses the alpha mask and the item color as tint.
struct EquipmentIconAtlasSource {
    static constexpr int width = 768;
    static constexpr int height = 16;

    static const std::vector<std::uint8_t>& pixels() {
        static const std::vector<std::uint8_t> empty;
        const auto& atlas = original_equipment_font_atlas();
        return atlas.valid() ? atlas.rgba : empty;
    }

    static void upload(TextureUnpack::BindBuffer bind_buffer, const void* pixels) {
        constexpr GLenum rgba8 = 0x8058;
        constexpr GLenum clamp_to_edge = 0x812F;
        constexpr GLint nearest = 0x2600;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, nearest);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, nearest);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp_to_edge);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp_to_edge);
        const TextureUnpack unpack(bind_buffer);
        glTexImage2D(GL_TEXTURE_2D, 0, rgba8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    }
};

using EquipmentIconAtlas = SharedAtlasTexture<EquipmentIconAtlasSource>;

}  // namespace opendrip
