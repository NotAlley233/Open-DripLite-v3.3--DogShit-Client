#pragma once

#include "sdf_text_atlas.hpp"
#include "shared_atlas_gl.hpp"

namespace opendrip::sdf_text_atlas {

inline constexpr GLuint upload_unit = atlas_upload_unit;

struct AtlasSource {
    static constexpr auto width = atlas_width;
    static constexpr auto height = atlas_height;

    static const auto& pixels() { return make_atlas(); }

    static void upload(TextureUnpack::BindBuffer bind_buffer, const void* pixels) {
        constexpr GLenum swizzle_green = 0x8E43, swizzle_blue = 0x8E44, swizzle_alpha = 0x8E45;
        constexpr GLenum rg = 0x8227;
        constexpr GLint rg8 = 0x822B;
        // The world shader reads RGB and the HUD reads red. Preserve coverage in alpha.
        glTexParameteri(GL_TEXTURE_2D, swizzle_green, GL_RED);
        glTexParameteri(GL_TEXTURE_2D, swizzle_blue, GL_RED);
        glTexParameteri(GL_TEXTURE_2D, swizzle_alpha, GL_GREEN);
        const TextureUnpack unpack(bind_buffer);
        glTexImage2D(GL_TEXTURE_2D, 0, rg8, width, height, 0, rg, GL_UNSIGNED_BYTE, pixels);
    }
};

using SharedTexture = SharedAtlasTexture<AtlasSource>;

} // namespace opendrip::sdf_text_atlas
