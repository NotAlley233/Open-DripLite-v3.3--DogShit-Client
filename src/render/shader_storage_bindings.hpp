#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/gl.h>

namespace opendrip {

inline constexpr GLenum shader_storage = 0x90d2;
inline constexpr GLenum shader_storage_binding = 0x90d3;

template<class Gl, std::size_t Count>
class StorageBindings {
public:
    StorageBindings(const Gl& api, const std::array<GLuint, Count>& slots, std::size_t count = Count)
        : gl(api), slots(slots), count(count) {
        glGetIntegerv(shader_storage_binding, &generic);
        for (std::size_t index = 0; index < count; ++index) {
            auto& binding = indexed[index];
            gl.GetIntegeri_v(shader_storage_binding, slots[index], &binding.buffer);
            if (binding.buffer != 0) {
                gl.GetInteger64i_v(storage_start, slots[index], &binding.start);
                gl.GetInteger64i_v(storage_size, slots[index], &binding.size);
            }
        }
    }

    ~StorageBindings() {
        for (std::size_t index = 0; index < count; ++index) {
            const auto binding = indexed[index];
            const auto slot = slots[index];
            if (binding.buffer != 0 && binding.size > 0) {
                gl.BindBufferRange(shader_storage, slot, binding.buffer, binding.start, binding.size);
            } else {
                gl.BindBufferBase(shader_storage, slot, binding.buffer);
            }
        }
        gl.BindBuffer(shader_storage, generic);
    }

    StorageBindings(const StorageBindings&) = delete;
    StorageBindings& operator=(const StorageBindings&) = delete;

private:
    static constexpr GLenum storage_start = 0x90d4;
    static constexpr GLenum storage_size = 0x90d5;

    struct Binding {
        GLint buffer = 0;
        std::int64_t start = 0, size = 0;
    };

    const Gl& gl;
    const std::array<GLuint, Count>& slots;
    const std::size_t count;
    GLint generic = 0;
    std::array<Binding, Count> indexed{};
};

}
