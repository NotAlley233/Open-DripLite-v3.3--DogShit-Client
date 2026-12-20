#include "world_depth_gl.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <GL/gl.h>
#include <cstdint>
#include <utility>

namespace opendrip {
namespace {

thread_local WorldRasterScope* active_world_raster = nullptr;
constexpr GLenum texture0 = 0x84c0;
constexpr GLenum active_texture = 0x84e0;
constexpr unsigned int first_world_texture = 4;

void set_gl_test(GLenum capability, bool enabled) {
    if (enabled) {
        glEnable(capability);
    } else {
        glDisable(capability);
    }
}

}

WorldRasterScope::WorldRasterScope(std::optional<WorldDepthState> depth, std::optional<bool> cull,
                                   std::optional<bool> blend_enabled, std::optional<bool> lighting,
                                   std::optional<WorldAlphaState> alpha) noexcept
    : previous_(active_world_raster), context_(wglGetCurrentContext()), depth_(depth), cull_(cull), lighting_(lighting),
      alpha_(alpha) {
    if (blend_enabled) {
        blend_ = WorldBlendState{*blend_enabled};
    }
    active_world_raster = this;
}

WorldRasterScope::~WorldRasterScope() {
    if (active_texture_ && wglGetCurrentContext() == context_) {
        active_texture_(original_texture_selector_);
    }
    active_world_raster = previous_;
}

WorldRasterScope* WorldRasterScope::current() noexcept {
    return active_world_raster && active_world_raster->context_ == wglGetCurrentContext() ? active_world_raster : nullptr;
}

void WorldRasterScope::begin_textures(WorldTextureState state, bool fixed_pipeline, ActiveTexture select) noexcept {
    if (!select) {
        const auto address = reinterpret_cast<std::intptr_t>(wglGetProcAddress("glActiveTexture"));
        if (address >= -1 && address <= 3) {
            return;
        }
        select = reinterpret_cast<ActiveTexture>(address);
    }
    active_texture_ = select;
    GLint selector = texture0;
    glGetIntegerv(active_texture, &selector);
    original_texture_selector_ = static_cast<unsigned int>(selector);
    const auto initial_unit = state.active_unit >= 0 && state.active_unit < 4 ? state.active_unit : 0;
    texture_enabled_baseline_ = state.enabled[initial_unit];
    fixed_texture_ = fixed_pipeline;
    active_texture_(texture0 + first_world_texture);
    state.active_unit = first_world_texture;
    textures_ = state;
}

void WorldRasterScope::select_texture_unit(unsigned int unit) noexcept {
    if (active_texture_ && unit < textures_->names.size() && textures_->active_unit != static_cast<int>(unit)) {
        textures_->active_unit = static_cast<int>(unit);
        active_texture_(texture0 + unit);
    }
}

void WorldRasterScope::set_texture_enabled(bool enabled) noexcept {
    if (!active_texture_ || !fixed_texture_) {
        return;
    }
    auto& lane = textures_->enabled[textures_->active_unit];
    const int current = lane == -1 ? texture_enabled_baseline_ : lane;
    if (current != static_cast<int>(enabled)) {
        lane = enabled;
        set_gl_test(GL_TEXTURE_2D, enabled);
    }
}

void WorldRasterScope::bind_source_texture(int name) noexcept {
    if (source_texture_ != name) {
        previous_source_texture_ = source_texture_;
        apply_source_texture(name);
    }
}

void WorldRasterScope::restore_source_texture() noexcept {
    if (source_texture_ != previous_source_texture_) {
        apply_source_texture(previous_source_texture_);
    }
}

void WorldRasterScope::apply_source_texture(int name) noexcept {
    source_texture_ = name;
    if (name >= 0) {
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(name));
    }
}

void WorldRasterScope::finish_textures() noexcept {
    if (!active_texture_) {
        return;
    }
    // The original visits four physical units while comparing the same logical slot.
    for (unsigned int unit = first_world_texture; unit < textures_->names.size(); ++unit) {
        active_texture_(texture0 + unit);
        set_texture_enabled(textures_->enabled[unit] == 1);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(textures_->names[unit]));
    }
    textures_->active_unit = 0;
    active_texture_(texture0);
    active_texture_ = nullptr;
}

WorldDepthRestore::WorldDepthRestore()
    : test_enabled_(glIsEnabled(GL_DEPTH_TEST) == GL_TRUE), scope_(WorldRasterScope::current()),
      cached_depth_(scope_ ? scope_->depth_ : std::nullopt) {
    glGetIntegerv(GL_DEPTH_FUNC, &function_);
    GLboolean write_enabled = GL_FALSE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &write_enabled);
    write_enabled_ = write_enabled == GL_TRUE;
}

WorldDepthRestore::~WorldDepthRestore() {
    if (!restore_) {
        return;
    }
    GLint depth_function = function_;
    glGetIntegerv(GL_DEPTH_FUNC, &depth_function);
    if (depth_function != function_) {
        glDepthFunc(static_cast<GLenum>(function_));
    }
    GLboolean depth_write = write_enabled_ ? GL_TRUE : GL_FALSE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
    if ((depth_write == GL_TRUE) != write_enabled_) {
        glDepthMask(write_enabled_ ? GL_TRUE : GL_FALSE);
    }
    if ((glIsEnabled(GL_DEPTH_TEST) == GL_TRUE) != test_enabled_) {
        set_gl_test(GL_DEPTH_TEST, test_enabled_);
    }
    if (scope_ && scope_ == WorldRasterScope::current()) {
        scope_->depth_ = cached_depth_;
    }
}

WorldCullRestore::WorldCullRestore()
    : enabled_(glIsEnabled(GL_CULL_FACE) == GL_TRUE), scope_(WorldRasterScope::current()),
      cached_(scope_ ? scope_->cull_ : std::nullopt) {}

WorldCullRestore::~WorldCullRestore() {
    if (restore_) {
        if ((glIsEnabled(GL_CULL_FACE) == GL_TRUE) != enabled_) {
            set_gl_test(GL_CULL_FACE, enabled_);
        }
        if (scope_ && scope_ == WorldRasterScope::current()) {
            scope_->cull_ = cached_;
        }
    }
}

void set_world_depth_test(bool enabled) {
    auto* scope = WorldRasterScope::current();
    const bool current = scope && scope->depth_ ? std::exchange(scope->depth_->test, enabled)
                                                : glIsEnabled(GL_DEPTH_TEST) == GL_TRUE;
    if (current != enabled) {
        set_gl_test(GL_DEPTH_TEST, enabled);
    }
}

void set_world_depth_write(bool enabled) {
    auto* scope = WorldRasterScope::current();
    if (scope && scope->depth_) {
        if (std::exchange(scope->depth_->write, enabled) == enabled) {
            return;
        }
    } else {
        GLboolean current = GL_FALSE;
        glGetBooleanv(GL_DEPTH_WRITEMASK, &current);
        if ((current == GL_TRUE) == enabled) {
            return;
        }
    }
    glDepthMask(enabled ? GL_TRUE : GL_FALSE);
}

void set_world_depth_function(int function) {
    auto* scope = WorldRasterScope::current();
    GLint current = 0;
    if (scope && scope->depth_) {
        current = std::exchange(scope->depth_->function, function);
    } else {
        glGetIntegerv(GL_DEPTH_FUNC, &current);
    }
    if (current != function) {
        glDepthFunc(static_cast<GLenum>(function));
    }
}

void set_world_cull_test(bool enabled) {
    auto* scope = WorldRasterScope::current();
    const bool current = scope && scope->cull_ ? std::exchange(*scope->cull_, enabled)
                                               : glIsEnabled(GL_CULL_FACE) == GL_TRUE;
    if (current != enabled) {
        set_gl_test(GL_CULL_FACE, enabled);
    }
}

bool world_blend_tracked() noexcept {
    const auto* scope = WorldRasterScope::current();
    return scope && scope->blend();
}

bool world_lighting_tracked() noexcept {
    const auto* scope = WorldRasterScope::current();
    return scope && scope->lighting();
}

void set_world_lighting(bool enabled) {
    auto* scope = WorldRasterScope::current();
    if (scope && scope->lighting_ && std::exchange(*scope->lighting_, enabled) != enabled) {
        set_gl_test(GL_LIGHTING, enabled);
    }
}

bool world_alpha_tracked() noexcept {
    const auto* scope = WorldRasterScope::current();
    return scope && scope->alpha();
}

void set_world_alpha_test(bool enabled) {
    auto* scope = WorldRasterScope::current();
    if (scope && scope->alpha_ && std::exchange(scope->alpha_->enabled, enabled) != enabled) {
        set_gl_test(GL_ALPHA_TEST, enabled);
    }
}

void set_world_alpha_function(int function, float reference) {
    auto* scope = WorldRasterScope::current();
    if (!scope || !scope->alpha_) {
        return;
    }
    auto& alpha = *scope->alpha_;
    if (alpha.function != function || alpha.reference != reference) {
        alpha.function = function;
        alpha.reference = reference;
        glAlphaFunc(static_cast<GLenum>(function), reference);
    }
}

void set_world_line_smooth(bool enabled) {
    auto* scope = WorldRasterScope::current();
    // The legacy line-smooth cache starts unknown and has no Java baseline.
    if (scope && scope->track_line_smooth_ && std::exchange(scope->line_smooth_, enabled) != enabled) {
        set_gl_test(GL_LINE_SMOOTH, enabled);
    }
}

WorldRasterScope* world_texture_scope() noexcept {
    auto* scope = WorldRasterScope::current();
    return scope && scope->textures() ? scope : nullptr;
}

void set_world_texture_enabled(bool enabled) noexcept {
    if (auto* scope = world_texture_scope()) {
        scope->set_texture_enabled(enabled);
    }
}

void set_world_blend_enabled(bool enabled) {
    auto* scope = WorldRasterScope::current();
    if (scope && scope->blend_ && std::exchange(scope->blend_->enabled, enabled) != enabled) {
        set_gl_test(GL_BLEND, enabled);
    }
}

void set_world_blend_function(int source, int destination) {
    auto* scope = WorldRasterScope::current();
    if (!scope || !scope->blend_) {
        return;
    }
    auto& blend = *scope->blend_;
    if (blend.source != source || blend.destination != destination) {
        blend.source = source;
        blend.destination = destination;
        glBlendFunc(static_cast<GLenum>(source), static_cast<GLenum>(destination));
    }
}

void enable_world_depth_test() { set_world_depth_test(true); }
void disable_world_depth_test() { set_world_depth_test(false); }
void enable_world_depth_write() { set_world_depth_write(true); }
void enable_world_cull_test() { set_world_cull_test(true); }

void prepare_world_depth_clear() {
    enable_world_cull_test();
    enable_world_depth_test();
    set_world_depth_function(GL_LEQUAL);
    enable_world_depth_write();
    set_world_texture_enabled(true);
    set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

}
