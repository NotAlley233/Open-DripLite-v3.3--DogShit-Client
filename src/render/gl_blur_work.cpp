#include "gl_blur_work.hpp"
#include "world_depth_gl.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>

#include <cstring>
#include <new>
#include <string_view>

namespace opendrip {
namespace {

constexpr GLenum framebuffer = 0x8D40;
constexpr GLenum draw_framebuffer = 0x8CA9;
constexpr GLenum read_framebuffer = 0x8CA8;
constexpr GLenum draw_framebuffer_binding = 0x8CA6;
constexpr GLenum read_framebuffer_binding = 0x8CAA;
constexpr GLenum color_attachment0 = 0x8CE0;
constexpr GLenum complete_framebuffer = 0x8CD5;
constexpr GLenum renderbuffer = 0x8D41;
constexpr GLenum renderbuffer_binding = 0x8CA7;
constexpr GLenum max_renderbuffer_size = 0x84E8;
constexpr GLenum depth_attachment = 0x8D00;
constexpr GLenum stencil_attachment = 0x8D20;
constexpr GLenum depth_component24 = 0x81A6;
constexpr GLenum stencil_index8 = 0x8D48;
constexpr GLenum pixel_unpack_buffer = 0x88EC;
constexpr GLenum pixel_unpack_binding = 0x88EF;
constexpr GLenum clamp_to_edge = 0x812F;
constexpr GLint rgba16f = 0x881A;

constexpr auto target_count = static_cast<std::size_t>(SharedTarget::count);
constexpr auto blur_slot = static_cast<std::size_t>(SharedTarget::blur_work);

struct TargetFormat {
    GLint color;
    GLenum auxiliary = 0;
};

// Allocation order of the shared target group at 0x30ea60.
constexpr std::array<TargetFormat, target_count> target_formats{{
    {GL_RGBA8, depth_component24}, {GL_RGBA8, depth_component24}, {GL_RGBA8, depth_component24},
    {GL_RGBA8, depth_component24}, {GL_RGBA8, depth_component24}, {GL_RGBA8, depth_component24},
    {rgba16f, depth_component24}, {rgba16f, depth_component24}, {rgba16f, depth_component24},
    {rgba16f}, {rgba16f}, {rgba16f}, {rgba16f},
    {GL_RGBA8}, {GL_RGBA8}, {GL_RGBA8}, {GL_RGBA8},
    {GL_RGBA8, depth_component24}, {GL_RGBA8, stencil_index8}, {GL_RGBA8, stencil_index8},
}};

template<typename Function>
Function load_gl(const char* name) {
    const auto address = wglGetProcAddress(name);
    const auto value = reinterpret_cast<std::intptr_t>(address);
    if (value >= -1 && value <= 3) {
        return nullptr;
    }
    Function function;
    static_assert(sizeof(function) == sizeof(address));
    std::memcpy(&function, &address, sizeof(function));
    return function;
}

using IndexedViewport = void (APIENTRY*)(GLuint, GLfloat, GLfloat, GLfloat, GLfloat);

IndexedViewport load_indexed_viewport() {
    const auto indexed = load_gl<IndexedViewport>("glViewportIndexedf");
    if (!indexed) {
        return nullptr;
    }
    const auto* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    if (!version || version[0] < '3') {
        return nullptr;
    }
    GLint major = 0, minor = 0;
    glGetIntegerv(0x821B, &major);  // GL_MAJOR_VERSION
    glGetIntegerv(0x821C, &minor);  // GL_MINOR_VERSION
    if (major > 4 || (major == 4 && minor >= 1)) {
        return indexed;
    }
    using GetStringi = const GLubyte* (APIENTRY*)(GLenum, GLuint);
    const auto string_at = load_gl<GetStringi>("glGetStringi");
    if (!string_at) {
        return nullptr;
    }
    GLint count = 0;
    glGetIntegerv(0x821D, &count);  // GL_NUM_EXTENSIONS
    for (GLint index = 0; index < count; ++index) {
        const auto* extension = reinterpret_cast<const char*>(string_at(GL_EXTENSIONS, index));
        if (extension && std::string_view(extension) == "GL_ARB_viewport_array") {
            return indexed;
        }
    }
    return nullptr;
}

void apply_viewport(IndexedViewport indexed, const std::array<GLfloat, 4>& bounds) {
    if (indexed) {
        indexed(0, bounds[0], bounds[1], bounds[2], bounds[3]);
    } else {
        glViewport(static_cast<GLint>(bounds[0]), static_cast<GLint>(bounds[1]),
                   static_cast<GLsizei>(bounds[2]), static_cast<GLsizei>(bounds[3]));
    }
}

struct Gl {
#define LOAD_GL(result, name, ...) \
    using name##Function = result (APIENTRY*)(__VA_ARGS__); \
    name##Function name = load_gl<name##Function>("gl" #name);
    LOAD_GL(void, GenFramebuffers, GLsizei, GLuint*)
    LOAD_GL(void, DeleteFramebuffers, GLsizei, const GLuint*)
    LOAD_GL(void, BindFramebuffer, GLenum, GLuint)
    LOAD_GL(void, FramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint)
    LOAD_GL(GLenum, CheckFramebufferStatus, GLenum)
    LOAD_GL(void, BindBuffer, GLenum, GLuint)
    LOAD_GL(void, ClearBufferfv, GLenum, GLint, const GLfloat*)
    LOAD_GL(void, GenRenderbuffers, GLsizei, GLuint*)
    LOAD_GL(void, DeleteRenderbuffers, GLsizei, const GLuint*)
    LOAD_GL(void, BindRenderbuffer, GLenum, GLuint)
    LOAD_GL(void, RenderbufferStorage, GLenum, GLenum, GLsizei, GLsizei)
    LOAD_GL(void, FramebufferRenderbuffer, GLenum, GLenum, GLenum, GLuint)
#undef LOAD_GL

    IndexedViewport indexed_viewport = load_indexed_viewport();

    explicit operator bool() const {
        return GenFramebuffers && DeleteFramebuffers && BindFramebuffer && FramebufferTexture2D &&
               CheckFramebufferStatus && BindBuffer && ClearBufferfv;
    }

    bool attachments_available() const {
        return GenRenderbuffers && DeleteRenderbuffers && BindRenderbuffer && RenderbufferStorage &&
               FramebufferRenderbuffer;
    }
};

bool fits_texture_limit(int width, int height) {
    GLint limit = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &limit);
    return width > 0 && height > 0 && width <= limit && height <= limit;
}

void configure_texture(GLint filter) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp_to_edge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp_to_edge);
}

void define_storage(const Gl& gl, int width, int height, GLint format = rgba16f) {
    GLint unpack = 0;
    glGetIntegerv(pixel_unpack_binding, &unpack);
    gl.BindBuffer(pixel_unpack_buffer, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, format, width, height, 0, GL_RGBA,
                 format == rgba16f ? GL_FLOAT : GL_UNSIGNED_BYTE, nullptr);
    gl.BindBuffer(pixel_unpack_buffer, static_cast<GLuint>(unpack));
}

void release_target(const Gl& gl, const GlRenderTarget& target) {
    if (target.framebuffer) {
        gl.DeleteFramebuffers(1, &target.framebuffer);
    }
    if (target.texture) {
        glDeleteTextures(1, &target.texture);
    }
    if (target.auxiliary) {
        gl.DeleteRenderbuffers(1, &target.auxiliary);
    }
}

bool allocate_target(const Gl& gl, GlRenderTarget& target, int width, int height, TargetFormat format,
                     GLenum framebuffer_target = draw_framebuffer, WorldRasterScope* textures = nullptr) {
    gl.GenFramebuffers(1, &target.framebuffer);
    glGenTextures(1, &target.texture);
    if (!target.framebuffer || !target.texture) {
        return false;
    }
    if (textures) {
        gl.BindFramebuffer(framebuffer_target, target.framebuffer);
        textures->select_texture_unit(4);
        textures->bind_source_texture(static_cast<int>(target.texture));
    } else {
        glBindTexture(GL_TEXTURE_2D, target.texture);
    }
    configure_texture(GL_NEAREST);
    define_storage(gl, width, height, format.color);
    if (!textures) {
        gl.BindFramebuffer(framebuffer_target, target.framebuffer);
    }
    gl.FramebufferTexture2D(framebuffer_target, color_attachment0, GL_TEXTURE_2D, target.texture, 0);
    if (textures) {
        textures->restore_source_texture();
    }
    if (format.auxiliary) {
        gl.GenRenderbuffers(1, &target.auxiliary);
        if (!target.auxiliary) {
            return false;
        }
        gl.BindRenderbuffer(renderbuffer, target.auxiliary);
        gl.RenderbufferStorage(renderbuffer, format.auxiliary, width, height);
        const GLenum attachment = format.auxiliary == stencil_index8 ? stencil_attachment : depth_attachment;
        gl.FramebufferRenderbuffer(framebuffer_target, attachment, renderbuffer, target.auxiliary);
    }
    glDrawBuffer(color_attachment0);
    if (gl.CheckFramebufferStatus(framebuffer_target) != complete_framebuffer) {
        return false;
    }
    target.width = width;
    target.height = height;
    return true;
}

void initialize_target(const Gl& gl, GLenum auxiliary) {
    constexpr GLfloat transparent[4]{};
    gl.ClearBufferfv(GL_COLOR, 0, transparent);
    if (auxiliary == depth_component24) {
        constexpr GLfloat far_plane = 1.0f;
        gl.ClearBufferfv(GL_DEPTH, 0, &far_plane);
    } else if (auxiliary == stencil_index8) {
        glClear(GL_STENCIL_BUFFER_BIT);
    }
}

struct AllocationBindings {
    explicit AllocationBindings(const Gl& gl) : gl(gl) {
        glGetIntegerv(draw_framebuffer_binding, &draw);
        glGetIntegerv(read_framebuffer_binding, &read);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        glGetIntegerv(renderbuffer_binding, &auxiliary);
        glGetFloatv(GL_VIEWPORT, previous_viewport.data());
    }

    ~AllocationBindings() {
        if (world && world->tracks_framebuffer()) {
            world->restore_main_framebuffer(true);
        } else {
            gl.BindFramebuffer(draw_framebuffer, static_cast<GLuint>(draw));
            gl.BindFramebuffer(read_framebuffer, static_cast<GLuint>(read));
        }
        if (restore_texture) {
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture));
        }
        gl.BindRenderbuffer(renderbuffer, static_cast<GLuint>(auxiliary));
        if (!world) {
            viewport(previous_viewport);
        }
    }

    void viewport(const std::array<GLfloat, 4>& bounds) const {
        apply_viewport(gl.indexed_viewport, bounds);
    }

    void replace(const GlRenderTarget& old, const GlRenderTarget& next) {
        const auto remap = [](GLint& binding, GLuint before, GLuint after) {
            if (before != 0 && static_cast<GLuint>(binding) == before) {
                binding = static_cast<GLint>(after);
            }
        };
        remap(draw, old.framebuffer, next.framebuffer);
        remap(read, old.framebuffer, next.framebuffer);
        remap(texture, old.texture, next.texture);
        remap(auxiliary, old.auxiliary, next.auxiliary);
    }

    const Gl& gl;
    WorldRenderScope* world = nullptr;
    bool restore_texture = true;
    GLint draw = 0, read = 0, texture = 0, auxiliary = 0;
    std::array<GLfloat, 4> previous_viewport{};
};

struct FilterTextures {
    std::array<GLuint, 2> names{};
    std::array<int, 2> source_size{};
    std::array<int, 2> size{};

    bool prepare(const Gl& gl, int width, int height) {
        if (source_size == std::array{width, height}) {
            return true;
        }
        const auto reduced_width = static_cast<int>(static_cast<float>(width) * 0.75f);
        const auto reduced_height = static_cast<int>(static_cast<float>(height) * 0.75f);
        if (!fits_texture_limit(reduced_width, reduced_height)) {
            return false;
        }
        // A failed upload can leave the two textures with different sizes.
        source_size = {};
        for (auto& name : names) {
            const bool create = !name;
            if (create) {
                glGenTextures(1, &name);
                if (!name) {
                    return false;
                }
            }
            glBindTexture(GL_TEXTURE_2D, name);
            if (create) {
                configure_texture(GL_LINEAR);
            }
            define_storage(gl, reduced_width, reduced_height);
            GLint stored_width = 0, stored_height = 0;
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &stored_width);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &stored_height);
            if (stored_width != reduced_width || stored_height != reduced_height) {
                return false;
            }
        }
        source_size = {width, height};
        size = {reduced_width, reduced_height};
        return true;
    }
};

}

struct GlBlurWork::State {
    explicit State(HGLRC current) : context(current) {}

    ~State() {
        if (wglGetCurrentContext() == context) {
            for (const auto& target : shared) {
                release_target(gl, target);
            }
            release_target(gl, frame);
            if (standalone) {
                gl.DeleteFramebuffers(1, &standalone);
            }
            glDeleteTextures(static_cast<GLsizei>(filter.names.size()), filter.names.data());
        }
    }

    const GlRenderTarget& frame_target() const noexcept {
        return shared[blur_slot].framebuffer ? shared[blur_slot] : frame;
    }

    HGLRC context;
    Gl gl;
    std::array<GlRenderTarget, target_count> shared{};
    std::array<int, 2> shared_size{};
    GlRenderTarget frame;
    FilterTextures filter;
    GLuint standalone = 0;
};

WorldRenderScope::WorldRenderScope(GlBlurWork& work, const std::array<int, 2>& physical_size,
                                   std::optional<std::uint32_t> main_framebuffer,
                                   const GlClearColorCache* clear_color_cache)
    : work_(work), previous_(work.world_render_),
      indexed_viewport_(work.state_ && work.state_->context == wglGetCurrentContext()
                            ? work.state_->gl.indexed_viewport : load_indexed_viewport()),
      cached_{0.f, 0.f, static_cast<float>(physical_size[0]), static_cast<float>(physical_size[1])},
      main_framebuffer_(main_framebuffer.value_or(0)), cached_framebuffer_(main_framebuffer_),
      target_clear_(clear_color_cache) {
    glGetFloatv(GL_VIEWPORT, original_.data());
    if (main_framebuffer) {
        bind_framebuffer_ = work.state_ && work.state_->context == wglGetCurrentContext()
                                ? work.state_->gl.BindFramebuffer
                                : load_gl<Gl::BindFramebufferFunction>("glBindFramebuffer");
        if (bind_framebuffer_) {
            glGetIntegerv(draw_framebuffer_binding, &original_framebuffers_[0]);
            glGetIntegerv(read_framebuffer_binding, &original_framebuffers_[1]);
        }
    }
    work_.world_render_ = this;
}

WorldRenderScope::~WorldRenderScope() {
    if (framebuffer_changed_) {
        bind_framebuffer_(draw_framebuffer, static_cast<GLuint>(original_framebuffers_[0]));
        bind_framebuffer_(read_framebuffer, static_cast<GLuint>(original_framebuffers_[1]));
    }
    std::array<GLfloat, 4> current{};
    glGetFloatv(GL_VIEWPORT, current.data());
    if (current != original_) {
        set_live_viewport(original_);
    }
    work_.world_render_ = previous_;
}

void WorldRenderScope::set_live_viewport(const std::array<float, 4>& bounds) const noexcept {
    apply_viewport(indexed_viewport_, bounds);
}

void WorldRenderScope::set_viewport(const std::array<float, 4>& bounds) noexcept {
    if (cached_ != bounds) {
        set_live_viewport(bounds);
        cached_ = bounds;
    }
}

void WorldRenderScope::bind_framebuffer(std::uint32_t name) noexcept {
    bind_framebuffer_(framebuffer, name);
    cached_framebuffer_ = name;
    framebuffer_changed_ = true;
}

void WorldRenderScope::set_framebuffer(std::uint32_t name) noexcept {
    if (tracks_framebuffer() && name != cached_framebuffer_) {
        bind_framebuffer(name);
    }
}

void WorldRenderScope::restore_main_framebuffer(bool force) noexcept {
    if (tracks_framebuffer() && (force || cached_framebuffer_ != main_framebuffer_)) {
        bind_framebuffer(main_framebuffer_);
    }
}

void WorldRenderScope::clear_target(std::uint32_t auxiliary_format) noexcept {
    target_clear_.clear(auxiliary_format);
}

void WorldRenderScope::publish_clear_values() {
    target_clear_.publish(GlTargetClear::UncachedValues::retain);
}

void WorldRenderScope::replace_framebuffer(std::uint32_t old_name, std::uint32_t new_name) noexcept {
    if (!tracks_framebuffer() || !old_name) {
        return;
    }
    for (auto& original : original_framebuffers_) {
        if (static_cast<GLuint>(original) == old_name) {
            original = static_cast<GLint>(new_name);
        }
    }
    if (main_framebuffer_ == old_name) {
        main_framebuffer_ = new_name;
    }
    if (cached_framebuffer_ == old_name) {
        cached_framebuffer_ = new_name;
    }
}

GlBlurWork::GlBlurWork() = default;
GlBlurWork::~GlBlurWork() = default;
GlBlurWork::GlBlurWork(GlBlurWork&&) noexcept = default;
GlBlurWork& GlBlurWork::operator=(GlBlurWork&&) noexcept = default;

GlTargetClear::GlTargetClear(const GlClearColorCache* cache) : cache_(cache ? *cache : GlClearColorCache{}) {
    if (cache_.read && cache_.write) {
        std::array<float, 4> color{};
        if (cache_.read(cache_.context, color)) {
            state_.cached_color = color;
        }
    }
}

GlTargetClear::~GlTargetClear() {
    if (state_.incoming_color && (state_.cached_color || *state_.incoming_color != std::array<float, 4>{})) {
        const auto& [r, g, b, a] = *state_.incoming_color;
        glClearColor(r, g, b, a);
    }
    if (state_.incoming_depth) {
        glClearDepth(*state_.incoming_depth);
    }
}

void GlTargetClear::publish(UncachedValues uncached) {
    const bool retain = state_.cached_color ? cache_.write(cache_.context, *state_.cached_color)
                                             : uncached == UncachedValues::retain;
    if (retain) {
        state_.incoming_color.reset();
        retain_depth();
    }
}

void GlTargetClear::retain_depth() noexcept {
    state_.incoming_depth.reset();
}

GlTargetClear::Checkpoint GlTargetClear::checkpoint() const noexcept {
    Checkpoint previous{state_, {}, 1.0};
    glGetFloatv(GL_COLOR_CLEAR_VALUE, previous.color.data());
    glGetDoublev(GL_DEPTH_CLEAR_VALUE, &previous.depth);
    return previous;
}

void GlTargetClear::restore(const Checkpoint& previous) noexcept {
    const auto& [r, g, b, a] = previous.color;
    glClearColor(r, g, b, a);
    glClearDepth(previous.depth);
    state_ = previous.state;
}

void GlTargetClear::clear(std::uint32_t auxiliary_format) noexcept {
    constexpr std::array<float, 4> transparent{};
    auto& cached = state_.cached_color;
    if (!state_.incoming_color && (!cached || *cached != transparent)) {
        auto& color = state_.incoming_color.emplace();
        glGetFloatv(GL_COLOR_CLEAR_VALUE, color.data());
        if (cached || color != transparent) {
            glClearColor(0, 0, 0, 0);
            if (cached) {
                *cached = transparent;
            }
        }
    }
    GLbitfield mask = GL_COLOR_BUFFER_BIT;
    if (auxiliary_format == depth_component24) {
        if (!state_.incoming_depth) {
            auto& depth = state_.incoming_depth.emplace(1.0);
            glGetDoublev(GL_DEPTH_CLEAR_VALUE, &depth);
        }
        glClearDepth(1.0);
        mask |= GL_DEPTH_BUFFER_BIT;
    } else if (auxiliary_format == stencil_index8) {
        mask |= GL_STENCIL_BUFFER_BIT;
    }
    glClear(mask);
}

SharedTargetAccess GlBlurWork::access_shared_targets(const std::array<int, 2>& physical_size,
                                                    GlTargetClear* window_clear) noexcept {
    const auto [width, height] = physical_size;
    const auto context = wglGetCurrentContext();
    if (width <= 0 || height <= 0 || !context || (state_ && state_->context != context)) {
        return SharedTargetAccess::failed;
    }

    std::unique_ptr<State> candidate;
    auto* state = state_.get();
    if (!state) {
        candidate.reset(new (std::nothrow) State(context));
        if (!candidate || !candidate->gl) {
            return SharedTargetAccess::failed;
        }
        state = candidate.get();
    }
    if (state->shared_size == physical_size) {
        return SharedTargetAccess::reused;
    }
    const auto& gl = state->gl;
    GLint limit = 0;
    glGetIntegerv(max_renderbuffer_size, &limit);
    if (!gl.attachments_available() || width > limit || height > limit || !fits_texture_limit(width, height)) {
        return SharedTargetAccess::failed;
    }

    AllocationBindings bindings(gl);
    bindings.viewport({0.f, 0.f, static_cast<float>(width), static_cast<float>(height)});
    const auto framebuffer_target = world_render_ && world_render_->tracks_framebuffer() ? framebuffer : draw_framebuffer;
    auto* world_clear = world_render_ && !window_clear ? &world_render_->target_clear_ : nullptr;
    const auto checkpoint = world_clear ? std::optional{world_clear->checkpoint()} : std::nullopt;
    auto* target_clear = window_clear ? window_clear : world_clear;
    auto* textures = world_render_ || window_clear ? world_texture_scope() : nullptr;
    std::array<GlRenderTarget, target_count> next{};
    for (std::size_t index = 0; index < next.size(); ++index) {
        const auto format = target_formats[index];
        if (!allocate_target(gl, next[index], width, height, format, framebuffer_target, textures)) {
            for (const auto& target : next) {
                release_target(gl, target);
            }
            if (checkpoint && index != 0) {
                world_clear->restore(*checkpoint);
            }
            return SharedTargetAccess::failed;
        }
        if (target_clear) {
            target_clear->clear(format.auxiliary);
        } else {
            initialize_target(gl, format.auxiliary);
        }
    }

    for (std::size_t index = 0; index < next.size(); ++index) {
        bindings.replace(state->shared[index], next[index]);
        if (world_render_) {
            world_render_->replace_framebuffer(state->shared[index].framebuffer, next[index].framebuffer);
        }
        release_target(gl, state->shared[index]);
    }
    bindings.replace(state->frame, next[blur_slot]);
    if (world_render_) {
        world_render_->replace_framebuffer(state->frame.framebuffer, next[blur_slot].framebuffer);
    }
    release_target(gl, state->frame);
    state->frame = {};
    state->shared = next;
    state->shared_size = physical_size;
    if (candidate) {
        state_ = std::move(candidate);
    }
    bindings.world = world_render_;
    bindings.restore_texture = !textures;
    return SharedTargetAccess::rebuilt;
}

const GlRenderTarget& GlBlurWork::shared_target(SharedTarget slot) const noexcept {
    return state_->shared[static_cast<std::size_t>(slot)];
}

bool GlBlurWork::ensure_current() {
    const auto context = wglGetCurrentContext();
    if (!context || (state_ && context != state_->context)) {
        return false;
    }
    if (!state_) {
        std::unique_ptr<State> next(new (std::nothrow) State(context));
        if (!next || !next->gl) {
            return false;
        }
        state_ = std::move(next);
    }
    return true;
}

bool GlBlurWork::matches_frame(int width, int height) const {
    if (!state_ || state_->context != wglGetCurrentContext()) {
        return false;
    }
    const auto& frame = state_->frame_target();
    return frame.framebuffer && frame.width == width && frame.height == height;
}

bool GlBlurWork::prepare_frame(int width, int height) {
    if (matches_frame(width, height)) {
        return true;
    }
    if (!ensure_current() || !fits_texture_limit(width, height)) {
        return false;
    }
    if (state_->shared[blur_slot].framebuffer) {
        return access_shared_targets({width, height}) != SharedTargetAccess::failed;
    }
    const auto& gl = state_->gl;
    GlRenderTarget next;
    if (!allocate_target(gl, next, width, height, {rgba16f})) {
        release_target(gl, next);
        return false;
    }
    initialize_target(gl, 0);
    release_target(gl, state_->frame);
    state_->frame = next;
    return true;
}

bool GlBlurWork::prepare_filter(int width, int height, BlurFramebuffer target) {
    if (width <= 0 || height <= 0 || !ensure_current() || !state_->filter.prepare(state_->gl, width, height)) {
        return false;
    }
    if (target == BlurFramebuffer::frame) {
        return state_->frame_target().framebuffer != 0;
    }
    if (!state_->standalone) {
        state_->gl.GenFramebuffers(1, &state_->standalone);
    }
    return state_->standalone != 0;
}

std::array<int, 2> GlBlurWork::filter_size() const {
    return state_->filter.size;
}

void GlBlurWork::bind(BlurFramebuffer target) const {
    const auto name = target == BlurFramebuffer::frame ? state_->frame_target().framebuffer : state_->standalone;
    if (world_render_ && world_render_->tracks_framebuffer()) {
        world_render_->set_framebuffer(name);
    } else {
        state_->gl.BindFramebuffer(framebuffer, name);
    }
}

std::uint32_t GlBlurWork::attach(std::size_t index) const {
    const auto texture = state_->filter.names[index];
    state_->gl.FramebufferTexture2D(framebuffer, color_attachment0, GL_TEXTURE_2D, texture, 0);
    return texture;
}

bool GlBlurWork::complete() const {
    return state_->gl.CheckFramebufferStatus(framebuffer) == complete_framebuffer;
}

bool GlBlurWork::stop() {
    if (state_ && state_->context != wglGetCurrentContext()) {
        return false;
    }
    state_.reset();
    return true;
}

}
