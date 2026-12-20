#include "name_tags_legacy_font.hpp"

#include "../jni_objects.hpp"
#include "../../modules/visual/fireballs_warning.hpp"
#include "../../modules/visual/name_tags_background.hpp"
#include "../../render/world_depth_gl.hpp"

#include <windows.h>
#include <GL/gl.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace opendrip {
namespace {

constexpr GLenum context_flags = 0x821e;
constexpr GLenum context_profile_mask = 0x9126;
constexpr GLenum num_extensions = 0x821d;
constexpr GLenum active_texture = 0x84e0;
constexpr GLenum texture0 = 0x84c0;
constexpr GLenum max_texture_units = 0x84e2;
constexpr GLenum current_program = 0x8b8d;
constexpr GLenum array_buffer = 0x8892;
constexpr GLenum array_buffer_binding = 0x8894;
constexpr GLenum pixel_unpack_buffer = 0x88ec;
constexpr GLenum pixel_unpack_buffer_binding = 0x88ef;
constexpr GLenum vertex_array_binding = 0x85b5;

template <typename Function>
Function gl_function(const char* name) {
    const auto address = reinterpret_cast<std::intptr_t>(wglGetProcAddress(name));
    return address == -1 || (address >= 0 && address <= 3) ? nullptr : reinterpret_cast<Function>(address);
}

using GlUseProgram = void (APIENTRY*)(GLuint);
using GlBindVertexArray = void (APIENTRY*)(GLuint);
using GlBindBuffer = void (APIENTRY*)(GLenum, GLuint);
using GlActiveTexture = void (APIENTRY*)(GLenum);
using GlGetStringi = const GLubyte* (APIENTRY*)(GLenum, GLuint);

bool compatibility_context(long major, long minor) {
    if (major < 3) {
        return true;
    }
    if (major > 3 || minor >= 2) {
        GLint mask = 0;
        glGetIntegerv(context_profile_mask, &mask);
        // A context created with legacy wglCreateContext can report a zero profile mask.
        return (mask & 1) == 0;
    }
    GLint flags = 0;
    glGetIntegerv(context_flags, &flags);
    if (flags & 1) {
        return false;
    }
    if (minor == 0) {
        return true;
    }
    const auto get_string = gl_function<GlGetStringi>("glGetStringi");
    GLint count = 0;
    glGetIntegerv(num_extensions, &count);
    for (GLint index = 0; get_string && index < count; ++index) {
        const auto* extension = reinterpret_cast<const char*>(get_string(GL_EXTENSIONS, static_cast<GLuint>(index)));
        if (extension && std::string_view(extension) == "GL_ARB_compatibility") {
            return true;
        }
    }
    return false;
}

bool attribute_stack_room(GLenum depth_name, GLenum maximum_name) {
    GLint depth = 0, maximum = 0;
    glGetIntegerv(depth_name, &depth);
    glGetIntegerv(maximum_name, &maximum);
    return depth < maximum;
}

bool finite(const std::array<float, 16>& matrix) {
    return std::all_of(matrix.begin(), matrix.end(), [](float value) { return std::isfinite(value); });
}

std::array<float, 16> model_view(const FireballWarningMatrix& view, const std::array<double, 16>& model) {
    std::array<float, 16> result;
    for (std::size_t column = 0; column < 16; column += 4) {
        for (std::size_t row = 0; row < 4; ++row) {
            result[column + row] = static_cast<float>(
                view[row] * model[column] + view[row + 4] * model[column + 1] +
                view[row + 8] * model[column + 2] + view[row + 12] * model[column + 3]);
        }
    }
    return result;
}

class LegacyGlState {
public:
    LegacyGlState(const std::array<float, 16>& projection, const std::array<float, 16>& model,
                  PlayerTagLegacyDrawState state) {
        const auto version = wglGetCurrentContext() ? reinterpret_cast<const char*>(glGetString(GL_VERSION)) : nullptr;
        if (!version) {
            return;
        }
        char* minor_start = nullptr;
        const long major = std::strtol(version, &minor_start, 10);
        const long minor = *minor_start == '.' ? std::strtol(minor_start + 1, nullptr, 10) : 0;
        if (major < 1 || !compatibility_context(major, minor) ||
            !attribute_stack_room(GL_ATTRIB_STACK_DEPTH, GL_MAX_ATTRIB_STACK_DEPTH) ||
            !attribute_stack_room(GL_CLIENT_ATTRIB_STACK_DEPTH, GL_MAX_CLIENT_ATTRIB_STACK_DEPTH)) {
            return;
        }

        if (major >= 2) {
            use_program_ = gl_function<GlUseProgram>("glUseProgram");
            if (!use_program_) {
                return;
            }
        }
        if (major >= 2 || minor >= 5) {
            bind_buffer_ = gl_function<GlBindBuffer>("glBindBuffer");
            if (!bind_buffer_) {
                return;
            }
        }
        has_unpack_buffer_ = major > 2 || (major == 2 && minor >= 1);
        GLint units = 1;
        if (major >= 2 || minor >= 3) {
            active_texture_ = gl_function<GlActiveTexture>("glActiveTexture");
            if (!active_texture_) {
                return;
            }
            glGetIntegerv(active_texture, &unit_);
            glGetIntegerv(max_texture_units, &units);
        }
        if (major >= 3) {
            bind_array_ = gl_function<GlBindVertexArray>("glBindVertexArray");
            if (!bind_array_) {
                return;
            }
        }
        glGetIntegerv(GL_MATRIX_MODE, &matrix_mode_);
        glGetDoublev(GL_MODELVIEW_MATRIX, model_.data());
        glGetDoublev(GL_PROJECTION_MATRIX, projection_.data());
        if (bind_array_) {
            glGetIntegerv(vertex_array_binding, &vertex_array_);
            bind_array_(0);
        }
        world_texture_ = world_texture_scope();
        const bool scoped = WorldRasterScope::current() != nullptr;
        if (world_texture_) {
            world_texture_->select_texture_unit(0);
            world_texture_->set_texture_enabled(true);
        }
        const bool tracked_alpha = world_alpha_tracked();
        if (tracked_alpha) {
            set_world_alpha_test(true);
        }
        glPushAttrib(GL_ALL_ATTRIB_BITS);
        glPushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
        if (use_program_) {
            glGetIntegerv(current_program, &program_);
            use_program_(0);
        }
        if (bind_buffer_) {
            glGetIntegerv(array_buffer_binding, &array_buffer_);
            bind_buffer_(array_buffer, 0);
            if (has_unpack_buffer_) {
                glGetIntegerv(pixel_unpack_buffer_binding, &unpack_buffer_);
                bind_buffer_(pixel_unpack_buffer, 0);
            }
        }
        if (!world_texture_) {
            if (active_texture_) {
                for (GLint index = 1; index < units; ++index) {
                    active_texture_(texture0 + static_cast<GLenum>(index));
                    glDisable(GL_TEXTURE_2D);
                }
                active_texture_(texture0);
            }
            glEnable(GL_TEXTURE_2D);
        }
        if (!tracked_alpha) {
            glEnable(GL_ALPHA_TEST);
            glAlphaFunc(GL_GEQUAL, 0.1f);
        }
        if (!scoped) {
            state.cull_enabled ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
            glEnable(GL_DEPTH_TEST);
            glDepthMask(GL_TRUE);
        }
        if (state.cull_back) {
            glCullFace(GL_BACK);
        }
        if (!world_lighting_tracked()) {
            glDisable(GL_LIGHTING);
        }
        if (!world_blend_tracked()) {
            glDisable(GL_BLEND);
            glBlendFunc(state.premultiplied ? GL_ONE : GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
        if (!scoped) {
            glDisable(GL_LINE_SMOOTH);
        }
        glShadeModel(GL_FLAT);
        glMatrixMode(GL_PROJECTION);
        glLoadMatrixf(projection.data());
        glMatrixMode(GL_MODELVIEW);
        glLoadMatrixf(model.data());
        ready_ = true;
    }

    ~LegacyGlState() {
        if (!ready_) {
            return;
        }
        glMatrixMode(GL_MODELVIEW);
        glLoadMatrixd(model_.data());
        glMatrixMode(GL_PROJECTION);
        glLoadMatrixd(projection_.data());
        glPopClientAttrib();
        glPopAttrib();
        glMatrixMode(static_cast<GLenum>(matrix_mode_));
        if (world_texture_) {
            world_texture_->select_texture_unit(4);
        } else if (active_texture_) {
            active_texture_(static_cast<GLenum>(unit_));
        }
        if (bind_array_) {
            bind_array_(static_cast<GLuint>(vertex_array_));
        }
        if (bind_buffer_) {
            bind_buffer_(array_buffer, static_cast<GLuint>(array_buffer_));
            if (has_unpack_buffer_) {
                bind_buffer_(pixel_unpack_buffer, static_cast<GLuint>(unpack_buffer_));
            }
        }
        if (use_program_) {
            use_program_(static_cast<GLuint>(program_));
        }
    }

    LegacyGlState(const LegacyGlState&) = delete;
    LegacyGlState& operator=(const LegacyGlState&) = delete;
    explicit operator bool() const { return ready_; }

private:
    GlUseProgram use_program_ = nullptr;
    GlBindVertexArray bind_array_ = nullptr;
    GlBindBuffer bind_buffer_ = nullptr;
    GlActiveTexture active_texture_ = nullptr;
    WorldRasterScope* world_texture_ = nullptr;
    GLint program_ = 0, vertex_array_ = 0, array_buffer_ = 0, unpack_buffer_ = 0;
    GLint matrix_mode_ = GL_MODELVIEW, unit_ = texture0;
    FireballWarningMatrix model_{}, projection_{};
    bool has_unpack_buffer_ = false, ready_ = false;
};

jfieldID static_field(JNIEnv* env, jclass owner, const char* name, const char* descriptor) {
    return checked_jni(env, host_get_static_field_id(env, owner, name, descriptor));
}

jfieldID field(JNIEnv* env, jclass owner, const char* name, const char* descriptor) {
    return checked_jni(env, host_get_field_id(env, owner, name, descriptor));
}

jobject field_object(JNIEnv* env, jobject owner, jfieldID id) {
    return id ? checked_jni(env, env->GetObjectField(owner, id)) : nullptr;
}

jobject static_object(JNIEnv* env, jclass owner, jfieldID id) {
    return id ? checked_jni(env, env->GetStaticObjectField(owner, id)) : nullptr;
}

jstring host_string(JNIEnv* env, std::string_view text) {
    return checked_jni(env, env->NewStringUTF(std::string(text).c_str()));
}

}

bool PlayerTagLegacyFont::bind(JNIEnv* env, jclass client_type, jobject font) {
    if (!env || !client_type || !font || env->ExceptionCheck()) {
        return false;
    }
    PlayerTagLegacyFont next;
    next.font_ = font;
    const auto font_class = checked_jni(env, env->GetObjectClass(font));
    if (!font_class) {
        return false;
    }
    next.measure_ = checked_jni(env, host_get_method_id(env, font_class, "a", "(Ljava/lang/String;)I"));
    next.draw_ = checked_jni(env, host_get_method_id(env, font_class, "a", "(Ljava/lang/String;FFIZ)I"));
    const JniClassLookup lookup(env, client_type);
    next.state_ = lookup.find("bfl");
    const auto alpha_class = lookup.find("bfl$a");
    const auto toggle_class = lookup.find("bfl$c");
    const auto texture_class = lookup.find("bfl$r");
    const auto color_class = lookup.find("bfl$e");
    if (!next.measure_ || !next.draw_ || !next.state_ || !alpha_class || !toggle_class || !texture_class ||
        !color_class) {
        return false;
    }
    const auto alpha = static_object(env, next.state_, static_field(env, next.state_, "a", "Lbfl$a;"));
    const auto textures = static_cast<jobjectArray>(
        static_object(env, next.state_, static_field(env, next.state_, "p", "[Lbfl$r;")));
    if (!alpha || !textures) {
        return false;
    }
    const auto units = env->GetArrayLength(textures);
    if (clear_jni_error(env) || units < 1) {
        return false;
    }
    next.texture_ = checked_jni(env, env->GetObjectArrayElement(textures, 0));
    next.color_ = static_object(env, next.state_, static_field(env, next.state_, "t", "Lbfl$e;"));
    next.alpha_ = field_object(env, alpha, field(env, alpha_class, "a", "Lbfl$c;"));
    next.texture_enable_ = next.texture_ ? field_object(env, next.texture_, field(env, texture_class, "a", "Lbfl$c;"))
                                         : nullptr;
    next.active_texture_ = static_field(env, next.state_, "o", "I");
    next.enabled_ = field(env, toggle_class, "b", "Z");
    next.binding_ = field(env, texture_class, "b", "I");
    constexpr std::array channels{"a", "b", "c", "d"};
    for (std::size_t index = 0; index < channels.size(); ++index) {
        next.rgba_[index] = field(env, color_class, channels[index], "F");
        if (!next.rgba_[index]) {
            return false;
        }
    }
    if (!next.alpha_ || !next.texture_enable_ || !next.color_ || !next.active_texture_ || !next.enabled_ ||
        !next.binding_) {
        return false;
    }
    *this = next;
    return true;
}

std::optional<int> PlayerTagLegacyFont::measure(JNIEnv* env, std::string_view text) const {
    if (!env || !measure_ || env->ExceptionCheck()) {
        return std::nullopt;
    }
    if (text.empty()) {
        return 0;
    }
    const LocalFrame refs(env, 2);
    const auto string = refs ? host_string(env, text) : nullptr;
    if (!string) {
        return std::nullopt;
    }
    const auto width = env->CallIntMethod(font_, measure_, string);
    return clear_jni_error(env) ? std::nullopt : std::optional<int>{width};
}

bool PlayerTagLegacyFont::draw(JNIEnv* env, const FireballWarningCamera& camera, const PlayerTagCpuPose& pose,
                              const std::vector<PlayerTagLine>& lines, PlayerTagLegacyDrawState state) const {
    if (!env || !draw_ || !camera.has_projection || !pose.host_text || env->ExceptionCheck()) {
        return false;
    }
    if (lines.empty()) {
        return true;
    }
    const auto model = model_view(camera.model_view, pose.model);
    std::array<float, 16> projection;
    std::copy(camera.projection.begin(), camera.projection.end(), projection.begin());
    projection[14] += 0.005f;
    if (!finite(model) || !finite(projection)) {
        return false;
    }

    const auto active_texture_unit = env->GetStaticIntField(state_, active_texture_);
    const auto alpha_enabled = env->GetBooleanField(alpha_, enabled_);
    const auto texture_enabled = env->GetBooleanField(texture_enable_, enabled_);
    const auto bound_texture = env->GetIntField(texture_, binding_);
    std::array<jfloat, 4> color;
    for (std::size_t index = 0; index < color.size(); ++index) {
        color[index] = env->GetFloatField(color_, rgba_[index]);
    }
    if (clear_jni_error(env)) {
        return false;
    }
    const LegacyGlState gl(projection, model, state);
    if (!gl) {
        return false;
    }

    // FontRenderer writes through GlStateManager's cache. Keep it in sync while using texture unit zero.
    env->SetStaticIntField(state_, active_texture_, 0);
    env->SetBooleanField(alpha_, enabled_, JNI_TRUE);
    env->SetBooleanField(texture_enable_, enabled_, JNI_TRUE);
    env->SetIntField(texture_, binding_, -1);
    env->SetFloatField(color_, rgba_[0], -1.0f);
    const auto restore_cache = [&] {
        env->SetStaticIntField(state_, active_texture_, active_texture_unit);
        env->SetBooleanField(alpha_, enabled_, alpha_enabled);
        env->SetBooleanField(texture_enable_, enabled_, texture_enabled);
        env->SetIntField(texture_, binding_, bound_texture);
        for (std::size_t index = 0; index < color.size(); ++index) {
            env->SetFloatField(color_, rgba_[index], color[index]);
        }
        return !clear_jni_error(env);
    };
    bool drawn = !clear_jni_error(env);
    try {
        for (const auto& line : lines) {
            if (!drawn) {
                break;
            }
            if (!line.text.empty()) {
                const LocalFrame refs(env, 2);
                const auto string = refs ? host_string(env, line.text) : nullptr;
                drawn = string != nullptr;
                if (string) {
                    env->CallIntMethod(font_, draw_, string, static_cast<jfloat>(line.offset[0]),
                                       0.0f, static_cast<jint>(line.argb), JNI_FALSE);
                    drawn = !clear_jni_error(env);
                }
            }
        }
    } catch (...) {
        restore_cache();
        throw;
    }
    return restore_cache() && drawn;
}

}
