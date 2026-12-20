#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>

#include <array>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace opendrip {

class TextureUnpack {
public:
    using BindBuffer = void (APIENTRY*)(GLenum, GLuint);

    explicit TextureUnpack(BindBuffer bind_buffer, GLint row_length = 0, GLint alignment = 1)
        : bind_buffer_(bind_buffer) {
        glGetIntegerv(unpack_binding, &buffer_);
        bind_buffer_(unpack_buffer, 0);
        const std::array<GLint, states.size()> layout{alignment, row_length, 0, 0};
        for (std::size_t index = 0; index < states.size(); ++index) {
            glGetIntegerv(states[index], &unpack_[index]);
            glPixelStorei(states[index], layout[index]);
        }
    }

    ~TextureUnpack() {
        for (std::size_t index = 0; index < states.size(); ++index) {
            glPixelStorei(states[index], unpack_[index]);
        }
        bind_buffer_(unpack_buffer, static_cast<GLuint>(buffer_));
    }

    TextureUnpack(const TextureUnpack&) = delete;
    TextureUnpack& operator=(const TextureUnpack&) = delete;

private:
    static constexpr GLenum unpack_buffer = 0x88EC;
    static constexpr GLenum unpack_binding = 0x88EF;
    static constexpr std::array<GLenum, 4> states{
        GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_PIXELS, GL_UNPACK_SKIP_ROWS,
    };

    BindBuffer bind_buffer_;
    std::array<GLint, states.size()> unpack_{};
    GLint buffer_ = 0;
};

inline constexpr GLuint atlas_upload_unit = 5;

template<class Source>
class SharedAtlasTexture {
public:
    using ActiveTexture = void (APIENTRY*)(GLenum);

    bool prepare(ActiveTexture active_texture, TextureUnpack::BindBuffer bind_buffer) {
        const HGLRC context = wglGetCurrentContext();
        if (!context || (texture_ && texture_->context != context)) {
            return false;
        }
        if (!texture_) {
            texture_ = acquire(context, active_texture, bind_buffer);
        }
        return static_cast<bool>(texture_);
    }

    // Uploads on unit 5 and binds for drawing on the caller's current unit.
    bool bind(ActiveTexture active_texture, TextureUnpack::BindBuffer bind_buffer) {
        if (!prepare(active_texture, bind_buffer)) {
            return false;
        }
        glBindTexture(GL_TEXTURE_2D, texture_->name);
        return true;
    }

    GLuint name() const noexcept { return texture_ ? texture_->name : 0; }

private:
    struct Texture {
        explicit Texture(HGLRC context) : context(context) {}

        ~Texture() {
            if (name && wglGetCurrentContext() == context) {
                glDeleteTextures(1, &name);
            }
        }

        bool upload(ActiveTexture active_texture, TextureUnpack::BindBuffer bind_buffer) {
            const auto& pixels = Source::pixels();
            if (pixels.empty()) {
                return false;
            }
            glGenTextures(1, &name);
            if (!name) {
                return false;
            }

            constexpr GLenum active_texture_state = 0x84E0;
            constexpr GLenum texture0 = 0x84C0;
            constexpr GLenum clamp_to_edge = 0x812F;
            GLint old_unit = 0, old_texture = 0;
            glGetIntegerv(active_texture_state, &old_unit);
            active_texture(texture0 + atlas_upload_unit);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &old_texture);
            glBindTexture(GL_TEXTURE_2D, name);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp_to_edge);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp_to_edge);
            Source::upload(bind_buffer, pixels.data());
            GLint width = 0, height = 0;
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(old_texture));
            active_texture(static_cast<GLenum>(old_unit));
            return width == Source::width && height == Source::height;
        }

        const HGLRC context;
        GLuint name = 0;
    };

    static std::shared_ptr<Texture> acquire(HGLRC context, ActiveTexture active_texture,
                                            TextureUnpack::BindBuffer bind_buffer) {
        static std::mutex mutex;
        static std::unordered_map<HGLRC, std::weak_ptr<Texture>> textures;
        {
            const std::lock_guard lock(mutex);
            for (auto item = textures.begin(); item != textures.end();) {
                if (item->second.expired()) {
                    item = textures.erase(item);
                } else {
                    ++item;
                }
            }
            if (const auto found = textures.find(context); found != textures.end()) {
                if (auto existing = found->second.lock()) {
                    return existing;
                }
            }
        }
        // A WGL context can be current on only one thread at a time.
        auto texture = std::make_shared<Texture>(context);
        if (!texture->upload(active_texture, bind_buffer)) {
            return {};
        }
        const std::lock_guard lock(mutex);
        textures.insert_or_assign(context, texture);
        return texture;
    }

    std::shared_ptr<Texture> texture_;
};

} // namespace opendrip
