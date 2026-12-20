#include <opendrip/hud.h>
#include <opendrip/hud_frame.h>
#include <opendrip/hud_list.h>
#include <opendrip/hud_notice.h>

#define NOMINMAX
#include "wgl_surface.hpp"
#include "../../src/render/visual/sdf_text_atlas_gl.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <vector>

namespace {

constexpr int width = 80;
constexpr int height = 64;
constexpr GLenum array_buffer = 0x8892;
constexpr GLenum array_buffer_binding = 0x8894;
constexpr GLenum element_buffer = 0x8893;
constexpr GLenum element_buffer_binding = 0x8895;
constexpr GLenum vao_binding = 0x85B5;
constexpr GLenum blend_src_rgb = 0x80C9;
constexpr GLenum blend_dst_rgb = 0x80C8;
constexpr GLenum blend_src_alpha = 0x80CB;
constexpr GLenum blend_dst_alpha = 0x80CA;
constexpr GLenum blend_equation_rgb = 0x8009;
constexpr GLenum blend_equation_alpha = 0x883D;
constexpr GLenum subtract = 0x800A;
constexpr GLenum reverse_subtract = 0x800B;
constexpr GLenum active_texture = 0x84E0;
constexpr GLenum texture0 = 0x84C0;
constexpr GLenum sampler_binding = 0x8919;
constexpr GLenum pixel_unpack_buffer = 0x88EC;
constexpr GLenum pixel_unpack_binding = 0x88EF;
constexpr GLenum draw_framebuffer_binding = 0x8CA6;
constexpr GLenum read_framebuffer = 0x8CA8;
constexpr GLenum read_framebuffer_binding = 0x8CAA;
constexpr GLenum color_attachment0 = 0x8CE0;
constexpr double shift_x = 3.25;
constexpr double shift_y = 5.5;

void check(bool condition, const char* expression, int line) {
    if (!condition) {
        std::fprintf(stderr, "line %d: %s\n", line, expression);
        std::exit(1);
    }
}

#define CHECK(condition) check((condition), #condition, __LINE__)

template<class Function>
Function gl_proc(const char* name) {
    const auto raw = wglGetProcAddress(name);
    CHECK(raw != nullptr);
    Function result;
    static_assert(sizeof(raw) == sizeof(result));
    std::memcpy(&result, &raw, sizeof(result));
    return result;
}

void test_shared_text_atlas(WglSurface& surface) {
    using opendrip::sdf_text_atlas::SharedTexture;
    const auto activate = gl_proc<SharedTexture::ActiveTexture>("glActiveTexture");
    const auto bind_buffer = gl_proc<opendrip::TextureUnpack::BindBuffer>("glBindBuffer");
    const auto current_value = [](GLenum state) {
        GLint value = 0;
        glGetIntegerv(state, &value);
        return value;
    };
    const auto texture_parameter = [](GLenum parameter) {
        GLint value = 0;
        glGetTexParameteriv(GL_TEXTURE_2D, parameter, &value);
        return value;
    };

    GLuint host_texture = 0, unpack = 0;
    glGenTextures(1, &host_texture);
    gl_proc<void (APIENTRY*)(GLsizei, GLuint*)>("glGenBuffers")(1, &unpack);
    activate(texture0 + 5);
    glBindTexture(GL_TEXTURE_2D, host_texture);
    activate(texture0 + 4);
    bind_buffer(pixel_unpack_buffer, unpack);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 19);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 2);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 3);

    SharedTexture first, second;
    CHECK(first.bind(activate, bind_buffer));
    const auto atlas = static_cast<GLuint>(current_value(GL_TEXTURE_BINDING_2D));
    CHECK(atlas && atlas != host_texture);
    CHECK(current_value(active_texture) == texture0 + 4);
    CHECK(current_value(pixel_unpack_binding) == static_cast<GLint>(unpack));
    CHECK(current_value(GL_UNPACK_ALIGNMENT) == 8);
    CHECK(current_value(GL_UNPACK_ROW_LENGTH) == 19);
    CHECK(current_value(GL_UNPACK_SKIP_PIXELS) == 2);
    CHECK(current_value(GL_UNPACK_SKIP_ROWS) == 3);
    CHECK(texture_parameter(GL_TEXTURE_MIN_FILTER) == GL_LINEAR);
    CHECK(texture_parameter(0x8E43) == GL_RED);  // GL_TEXTURE_SWIZZLE_G
    CHECK(texture_parameter(0x8E44) == GL_RED);  // GL_TEXTURE_SWIZZLE_B
    CHECK(texture_parameter(0x8E45) == GL_GREEN);  // GL_TEXTURE_SWIZZLE_A
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    CHECK(second.bind(activate, bind_buffer));
    CHECK(current_value(GL_TEXTURE_BINDING_2D) == static_cast<GLint>(atlas));
    CHECK(texture_parameter(GL_TEXTURE_MIN_FILTER) == GL_NEAREST);

    const HDC dc = wglGetCurrentDC();
    const HGLRC independent = wglCreateContext(dc);
    CHECK(independent && wglMakeCurrent(dc, independent));
    activate(texture0 + 4);
    CHECK(!first.bind(activate, bind_buffer));
    GLuint independent_atlas = 0;
    {
        SharedTexture isolated;
        CHECK(isolated.bind(activate, bind_buffer));
        independent_atlas = static_cast<GLuint>(current_value(GL_TEXTURE_BINDING_2D));
        CHECK(independent_atlas && texture_parameter(GL_TEXTURE_MIN_FILTER) == GL_LINEAR);
    }
    CHECK(!glIsTexture(independent_atlas));
    CHECK(glGetError() == GL_NO_ERROR);
    CHECK(surface.make_current());
    CHECK(wglDeleteContext(independent));

    first = {};
    CHECK(glIsTexture(atlas));
    CHECK(second.bind(activate, bind_buffer));
    CHECK(texture_parameter(GL_TEXTURE_MIN_FILTER) == GL_NEAREST);
    second = {};
    CHECK(!glIsTexture(atlas));
    activate(texture0 + 5);
    CHECK(current_value(GL_TEXTURE_BINDING_2D) == static_cast<GLint>(host_texture));
    glDeleteTextures(1, &host_texture);
    gl_proc<void (APIENTRY*)(GLsizei, const GLuint*)>("glDeleteBuffers")(1, &unpack);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    activate(texture0);
    CHECK(glGetError() == GL_NO_ERROR);
}

double coverage(const OpenDripHudRow& row, double x, double y) {
    const double px = (x - (row.x + row.width / 2.0)) / 2.0;
    const double py = (y - (row.y + row.height / 2.0)) / 2.0;
    const double r = (row.all_corners || (px <= 0.0 && py > 0.0)) ? row.radius / 2.0 : 0.0;
    const double qx = std::abs(px) - row.width / 4.0 + r;
    const double qy = std::abs(py) - row.height / 4.0 + r;
    const double distance = std::min(0.0, std::max(qx, qy)) +
                            std::hypot(std::max(0.0, qx), std::max(0.0, qy)) - r;
    const double alpha = std::clamp((distance + 0.2) / 0.4, 0.0, 1.0);
    return 1.0 - alpha * alpha * (3.0 - 2.0 * alpha);
}

using Rgba = std::array<double, 4>;

struct BlurImage {
    int width;
    int height;
    std::vector<Rgba> pixels;

    Rgba sample(double u, double v) const {
        const double x = u * width - 0.5;
        const double y = v * height - 0.5;
        const int left = static_cast<int>(std::floor(x));
        const int bottom = static_cast<int>(std::floor(y));
        const double sx = x - left;
        const double sy = y - bottom;
        Rgba result{};
        for (int dy = 0; dy < 2; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                const auto& pixel = pixels[std::clamp(bottom + dy, 0, height - 1) * width +
                                           std::clamp(left + dx, 0, width - 1)];
                const double weight = (dx ? sx : 1.0 - sx) * (dy ? sy : 1.0 - sy);
                for (size_t channel = 0; channel < result.size(); ++channel) {
                    result[channel] += pixel[channel] * weight;
                }
            }
        }
        return result;
    }
};

BlurImage reference_blur(const BlurImage& source, int width, int height, double scale, int level, bool expanded) {
    struct Tap { int x; int y; int weight; };
    constexpr Tap wide[]{{2, 0, 1}, {-2, 0, 1}, {0, 2, 1}, {0, -2, 1},
                         {1, 1, 2}, {-1, 1, 2}, {1, -1, 2}, {-1, -1, 2}};
    constexpr Tap narrow[]{{0, 0, 4}, {1, 0, 1}, {-1, 0, 1}, {0, 1, 1}, {0, -1, 1}};
    const auto* taps = expanded ? wide : narrow;
    const size_t count = expanded ? std::size(wide) : std::size(narrow);
    const double weight_sum = expanded ? 12.0 : 8.0;
    const double distance = std::ldexp(scale, level);
    BlurImage filtered{width, height, std::vector<Rgba>(static_cast<size_t>(width * height))};
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            auto& color = filtered.pixels[y * width + x];
            for (size_t index = 0; index < count; ++index) {
                const auto& tap = taps[index];
                const Rgba sample = source.sample((x + 0.5) / width + tap.x * distance / source.width,
                                                  (y + 0.5) / height + tap.y * distance / source.height);
                for (size_t channel = 0; channel < color.size(); ++channel) {
                    color[channel] += sample[channel] * tap.weight / weight_sum;
                }
            }
        }
    }
    return filtered;
}

struct CachedFixture {
    using ClearBuffer = void (APIENTRY*)(GLenum, GLint, const GLfloat*);
    ClearBuffer clear_buffer = gl_proc<ClearBuffer>("glClearBufferfv");
    int width = 0, height = 0;
    int stages = 0, texts = 0, effects = 0;
    static constexpr Rgba rows{0.2, 0, 0, 0.4};
    static constexpr Rgba elements{0, 0.4, 0, 0.6};
    static constexpr Rgba combined{0, 0, 0.4, 0.6};
    static constexpr Rgba foreground{0, 0.2, 0.2, 0.4};
    static constexpr Rgba scene{0.2, 0, 0.2, 0.4};

    void check_target() const {
        GLint viewport[4]{};
        glGetIntegerv(GL_VIEWPORT, viewport);
        CHECK(viewport[0] == 0 && viewport[1] == 0 && viewport[2] == width / 2 && viewport[3] == height / 2);
        GLint draw = 0, read = 0;
        glGetIntegerv(draw_framebuffer_binding, &draw);
        glGetIntegerv(read_framebuffer_binding, &read);
        CHECK(draw != 0 && read == draw);
    }

    void paint(const Rgba& color) const {
        check_target();
        const GLfloat rgba[]{static_cast<float>(color[0]), static_cast<float>(color[1]),
                             static_cast<float>(color[2]), static_cast<float>(color[3])};
        clear_buffer(GL_COLOR, 0, rgba);
        std::array<GLubyte, 4> pixel{};
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
        for (std::size_t channel = 0; channel < pixel.size(); ++channel) {
            CHECK(std::abs(pixel[channel] - std::lround(color[channel] * 255.0)) <= 1);
        }
    }

    static int stage(void* context, OpenDripHudLayer layer) {
        auto& self = *static_cast<CachedFixture*>(context);
        ++self.stages;
        switch (layer) {
            case OPENDRIP_HUD_ROWS: self.paint(rows); break;
            case OPENDRIP_HUD_ELEMENTS: self.paint(elements); break;
            case OPENDRIP_HUD_COMBINED: self.paint(combined); break;
            default: return 0;
        }
        return 1;
    }

    static int text(void* context, OpenDripHudLayer layer) {
        auto& self = *static_cast<CachedFixture*>(context);
        ++self.texts;
        if (layer == OPENDRIP_HUD_FOREGROUND) {
            self.paint(foreground);
        } else {
            self.check_target();
        }
        return 1;
    }

    static int effect(void* context) {
        auto& self = *static_cast<CachedFixture*>(context);
        ++self.effects;
        self.paint(scene);
        return 1;
    }
};

struct FrameBackgroundFixture {
    OpenDripHudGl* renderer;
    GLuint host_read;
    std::array<GLint, 4> viewport;
    std::vector<GLubyte> reference;
    bool rendered = false;

    void draw() const {
        const auto [x, y, w, h] = viewport;
        glViewport(x, y, w, h);
        const double projection[]{2.0 / w, 0, 0, 0, 0, -2.0 / h, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
        const OpenDripHudRow row{3.15f, 2.65f, 9.2f, 7.1f, 3.0f, 1, 1, 0};
        const OpenDripHudMaskV1 mask{sizeof(mask), 1, static_cast<float>(w), static_cast<float>(h), &row, 1,
                                    {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
        CHECK(opendrip_hud_gl_draw_background(renderer, &mask, projection, 1, 0) == OPENDRIP_OK);
        std::array<GLint, 4> actual{};
        glGetIntegerv(GL_VIEWPORT, actual.data());
        CHECK(actual == viewport);
    }

    std::vector<GLubyte> pixels() const {
        const auto [x, y, w, h] = viewport;
        std::vector<GLubyte> result(static_cast<size_t>(w) * h * 4);
        glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, result.data());
        return result;
    }

    static int stage(void* context, OpenDripHudLayer layer) {
        auto& self = *static_cast<FrameBackgroundFixture*>(context);
        if (layer != OPENDRIP_HUD_ROWS) {
            return 1;
        }
        const auto bind = gl_proc<void (APIENTRY*)(GLenum, GLuint)>("glBindFramebuffer");
        GLint draw = 0, read = 0;
        std::array<GLint, 4> viewport{};
        glGetIntegerv(draw_framebuffer_binding, &draw);
        glGetIntegerv(GL_VIEWPORT, viewport.data());
        bind(read_framebuffer, self.host_read);
        self.draw();
        glGetIntegerv(draw_framebuffer_binding, &read);
        CHECK(read == draw);
        glGetIntegerv(read_framebuffer_binding, &read);
        CHECK(read == static_cast<GLint>(self.host_read));
        bind(read_framebuffer, static_cast<GLuint>(draw));
        const auto actual = self.pixels();
        for (size_t index = 0; index < actual.size(); ++index) {
            CHECK(std::abs(actual[index] - self.reference[index]) <= 1);
        }
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        self.rendered = true;
        return 1;
    }
};

struct IndexedRasterFixture {
    using Query = void (APIENTRY*)(GLenum, GLuint, GLfloat*);
    using IsEnabled = GLboolean (APIENTRY*)(GLenum, GLuint);
    Query query;
    IsEnabled is_enabled;
    std::array<GLfloat, 4> secondary;
    std::array<GLint, 4> output;
    unsigned stages = 0;

    static int stage(void* context, OpenDripHudLayer) {
        auto& self = *static_cast<IndexedRasterFixture*>(context);
        std::array<GLint, 4> viewport{};
        glGetIntegerv(GL_VIEWPORT, viewport.data());
        CHECK((viewport == std::array{0, 0, self.output[2] / 2, self.output[3] / 2}));
        std::array<GLfloat, 4> secondary{};
        self.query(GL_VIEWPORT, 1, secondary.data());
        CHECK(secondary == self.secondary);
        CHECK(self.is_enabled(GL_SCISSOR_TEST, 0));
        CHECK(!self.is_enabled(GL_SCISSOR_TEST, 1));
        ++self.stages;
        return 1;
    }
};

void test_indexed_raster_state(OpenDripHudGl* renderer) {
    GLint major = 0, minor = 0;
    glGetIntegerv(0x821B, &major);
    glGetIntegerv(0x821C, &minor);
    if (major < 4 || (major == 4 && minor < 1)) {
        return;
    }

    const auto query = gl_proc<IndexedRasterFixture::Query>("glGetFloati_v");
    const auto is_enabled = gl_proc<IndexedRasterFixture::IsEnabled>("glIsEnabledi");
    const auto enable = gl_proc<void (APIENTRY*)(GLenum, GLuint)>("glEnablei");
    const auto disable = gl_proc<void (APIENTRY*)(GLenum, GLuint)>("glDisablei");
    const auto set = gl_proc<void (APIENTRY*)(GLuint, const GLfloat*)>("glViewportIndexedfv");
    constexpr std::array<std::array<GLfloat, 4>, 2> requested{{
        {3.25f, 4.5f, 60.25f, 48.75f}, {16.5f, 12.25f, 31.75f, 17.25f},
    }};
    std::array<std::array<GLfloat, 4>, 2> previous{}, expected{};
    for (GLuint index = 0; index < requested.size(); ++index) {
        query(GL_VIEWPORT, index, previous[index].data());
        set(index, requested[index].data());
        query(GL_VIEWPORT, index, expected[index].data());
    }

    const std::array previous_scissor{is_enabled(GL_SCISSOR_TEST, 0), is_enabled(GL_SCISSOR_TEST, 1)};
    enable(GL_SCISSOR_TEST, 0);
    disable(GL_SCISSOR_TEST, 1);
    IndexedRasterFixture fixture{query, is_enabled, expected[1], {}};
    glGetIntegerv(GL_VIEWPORT, fixture.output.data());
    const OpenDripHudGlFrameV1 frame{sizeof(frame), 9000, 0, 1, &fixture,
                                    IndexedRasterFixture::stage, nullptr, nullptr};
    CHECK(opendrip_hud_gl_draw_frame(renderer, &frame) == OPENDRIP_OK);
    CHECK(fixture.stages == 3);
    CHECK(is_enabled(GL_SCISSOR_TEST, 0));
    CHECK(!is_enabled(GL_SCISSOR_TEST, 1));
    for (GLuint index = 0; index < expected.size(); ++index) {
        std::array<GLfloat, 4> actual{};
        query(GL_VIEWPORT, index, actual.data());
        CHECK(actual == expected[index]);
        set(index, previous[index].data());
        (previous_scissor[index] ? enable : disable)(GL_SCISSOR_TEST, index);
    }
}

Rgba blend_pixel(Rgba dest, const Rgba& source, bool straight = false) {
    const double factor = straight ? source[3] : 1.0;
    for (size_t i = 0; i < dest.size(); ++i) {
        const double value = std::clamp(factor * source[i] + dest[i] * (1.0 - source[3]), 0.0, 1.0);
        dest[i] = std::round(value * 255.0) / 255.0;
    }
    return dest;
}

struct SceneFixture {
    static constexpr GLint view_left = 9, view_bottom = 7, view_width = 54, view_height = 40;
    static constexpr GLint layer_width = view_width / 2, layer_height = view_height / 2;
    static constexpr std::array<GLubyte, 4> external{102, 0, 51, 153};
    static constexpr Rgba elements{0, 51 / 255.0, 0, 102 / 255.0};
    static constexpr Rgba combined[]{
        {42 / 255.0, 0, 11 / 255.0, 84 / 255.0},
        {43 / 255.0, 23 / 255.0, 0, 85 / 255.0},
        {90 / 255.0, 44 / 255.0, 0, 190 / 255.0},
    };
    CachedFixture::ClearBuffer clear_buffer = gl_proc<CachedFixture::ClearBuffer>("glClearBufferfv");
    int32_t texture = 0;
    GLint effect_framebuffer = 0;
    int queries = 0;

    void paint(const Rgba& rgba) const {
        const float color[]{static_cast<float>(rgba[0]), static_cast<float>(rgba[1]),
                            static_cast<float>(rgba[2]), static_cast<float>(rgba[3])};
        clear_buffer(GL_COLOR, 0, color);
    }

    static int stage(void* context, OpenDripHudLayer layer) {
        const auto& scene = *static_cast<SceneFixture*>(context);
        if (layer == OPENDRIP_HUD_ELEMENTS) {
            scene.paint(elements);
        } else if (layer == OPENDRIP_HUD_COMBINED) {
            GLint box[4]{};
            glGetIntegerv(GL_SCISSOR_BOX, box);
            const auto was_enabled = glIsEnabled(GL_SCISSOR_TEST);
            glEnable(GL_SCISSOR_TEST);
            constexpr GLint stripe_width = layer_width / std::size(combined);
            for (GLint stripe = 0; stripe < static_cast<GLint>(std::size(combined)); ++stripe) {
                glScissor(stripe * stripe_width, 0, stripe_width, layer_height);
                scene.paint(combined[stripe]);
            }
            glScissor(box[0], box[1], box[2], box[3]);
            if (!was_enabled) {
                glDisable(GL_SCISSOR_TEST);
            }
        }
        return 1;
    }

    static int32_t query(void* context) {
        auto& scene = *static_cast<SceneFixture*>(context);
        ++scene.queries;
        glGetIntegerv(0x8CA6, &scene.effect_framebuffer);
        CHECK(scene.effect_framebuffer != 0);
        return scene.texture;
    }
};

void test_scene_effect(OpenDripHudGl* renderer, const Rgba& background) {
    const auto bind_buffer = gl_proc<void (APIENTRY*)(GLenum, GLuint)>("glBindBuffer");
    const auto bind_framebuffer = gl_proc<void (APIENTRY*)(GLenum, GLuint)>("glBindFramebuffer");
    // The second name remains unbound, so it has no texture storage or type.
    GLuint scene_textures[2]{};
    glGenTextures(2, scene_textures);
    const GLuint texture = scene_textures[0];
    const GLuint invalid_texture = scene_textures[1];
    GLint unpack = 0, texture_binding = 0, read_framebuffer = 0, draw_framebuffer = 0;
    glGetIntegerv(pixel_unpack_binding, &unpack);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture_binding);
    glGetIntegerv(0x8CAA, &read_framebuffer);
    glGetIntegerv(0x8CA6, &draw_framebuffer);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    bind_buffer(pixel_unpack_buffer, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, SceneFixture::external.data());
    bind_buffer(pixel_unpack_buffer, static_cast<GLuint>(unpack));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture_binding));
    glViewport(SceneFixture::view_left, SceneFixture::view_bottom, SceneFixture::view_width, SceneFixture::view_height);

    const auto stencil_func = gl_proc<void (APIENTRY*)(GLenum, GLenum, GLint, GLuint)>("glStencilFuncSeparate");
    const auto stencil_op = gl_proc<void (APIENTRY*)(GLenum, GLenum, GLenum, GLenum)>("glStencilOpSeparate");
    stencil_func(GL_FRONT, GL_GEQUAL, 3, 0x37);
    stencil_func(GL_BACK, GL_NOTEQUAL, 5, 0x6b);
    stencil_op(GL_FRONT, GL_REPLACE, GL_ZERO, GL_INCR);
    stencil_op(GL_BACK, GL_DECR, GL_INVERT, GL_KEEP);
    glEnable(GL_STENCIL_TEST);
    glAlphaFunc(GL_NEVER, 0.25f);
    glEnable(GL_ALPHA_TEST);
    const GLenum states[]{GL_STENCIL_FUNC, GL_STENCIL_REF, GL_STENCIL_VALUE_MASK, GL_STENCIL_WRITEMASK,
                          GL_STENCIL_FAIL, GL_STENCIL_PASS_DEPTH_FAIL, GL_STENCIL_PASS_DEPTH_PASS,
                          0x8800, 0x8CA3, 0x8CA4, 0x8CA5, 0x8801, 0x8802, 0x8803};
    std::array<GLint, std::size(states)> before{};
    for (size_t index = 0; index < before.size(); ++index) {
        glGetIntegerv(states[index], &before[index]);
    }

    SceneFixture scene;
    Rgba external{};
    std::transform(SceneFixture::external.begin(), SceneFixture::external.end(), external.begin(),
                   [](GLubyte value) { return value / 255.0; });
    const Rgba source = blend_pixel(external, SceneFixture::elements);
    struct Case {
        uint64_t time;
        int32_t mode;
        int32_t texture;
        int queries;
        bool populated;
        int status = OPENDRIP_OK;
    };
    const Case cases[]{
        {4500, 0, static_cast<int32_t>(texture), 1, true},
        {4500, 0, 0, 1, true},
        {5600, 0, static_cast<int32_t>(invalid_texture), 2, false, OPENDRIP_HOST_FAILURE},
        {5600, 0, -1, 3, false},
        {6700, 0, static_cast<int32_t>(texture), 4, true},
        {7800, 1, static_cast<int32_t>(texture), 4, false},
    };
    const auto expect_pixel = [](const GLubyte* pixel, const Rgba& expected) {
        for (size_t channel = 0; channel < expected.size(); ++channel) {
            CHECK(std::abs(pixel[channel] - std::lround(expected[channel] * 255.0)) <= 2);
        }
    };
    for (const auto& test : cases) {
        scene.texture = test.texture;
        glClearColor(static_cast<float>(background[0]), static_cast<float>(background[1]),
                     static_cast<float>(background[2]), static_cast<float>(background[3]));
        glClear(GL_COLOR_BUFFER_BIT);
        const OpenDripHudGlFrameV1 frame{sizeof(frame), test.time, test.mode, 0, &scene,
                                        SceneFixture::stage, nullptr, nullptr};
        CHECK(opendrip_hud_gl_draw_frame_with_scene(renderer, &frame, SceneFixture::query) == test.status);
        CHECK(scene.queries == test.queries);
        CHECK(glIsEnabled(GL_STENCIL_TEST));
        CHECK(glIsEnabled(GL_ALPHA_TEST));
        std::array<GLint, 4> viewport{};
        glGetIntegerv(GL_VIEWPORT, viewport.data());
        CHECK((viewport == std::array{SceneFixture::view_left, SceneFixture::view_bottom,
                                     SceneFixture::view_width, SceneFixture::view_height}));
        GLint draw_binding = 0, read_binding = 0;
        glGetIntegerv(0x8CA6, &draw_binding);
        glGetIntegerv(0x8CAA, &read_binding);
        CHECK(draw_binding == draw_framebuffer && read_binding == read_framebuffer);
        for (size_t index = 0; index < before.size(); ++index) {
            GLint current = 0;
            glGetIntegerv(states[index], &current);
            CHECK(current == before[index]);
        }
        for (GLint stripe = 0; stripe < static_cast<GLint>(std::size(SceneFixture::combined)); ++stripe) {
            const GLint x = stripe * (SceneFixture::layer_width / 3) + 3;
            constexpr GLint y = SceneFixture::layer_height / 2;
            const auto& combined = SceneFixture::combined[stripe];
            const bool masked = test.populated && stripe != 0;
            const Rgba effect = masked ? blend_pixel(combined, source) : Rgba{};
            bind_framebuffer(0x8CA8, static_cast<GLuint>(scene.effect_framebuffer));
            glReadBuffer(0x8CE0);
            GLubyte stencil = 0xff;
            GLubyte pixel[4]{};
            glReadPixels(x, y, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &stencil);
            CHECK(stencil == static_cast<GLubyte>(masked));
            glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
            expect_pixel(pixel, effect);

            bind_framebuffer(0x8CA8, static_cast<GLuint>(read_framebuffer));
            Rgba output = background;
            if (test.status == OPENDRIP_OK) {
                output = blend_pixel(output, SceneFixture::elements, test.mode == 0);
                if (test.mode == 0) {
                    output = blend_pixel(output, effect, true);
                }
                output = blend_pixel(output, combined);
            }
            glReadPixels(SceneFixture::view_left + x * 2, SceneFixture::view_bottom + y * 2,
                         1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
            expect_pixel(pixel, output);
        }
        CHECK(glGetError() == GL_NO_ERROR);
    }
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_STENCIL_TEST);
    glDeleteTextures(2, scene_textures);
}

struct LayerClearFixture {
    static constexpr GLfloat seed_depth = 0.25f;
    static constexpr GLint seed_stencil = 0xab;
    CachedFixture::ClearBuffer clear_depth = gl_proc<CachedFixture::ClearBuffer>("glClearBufferfv");
    using ClearStencil = void (APIENTRY*)(GLenum, GLint, const GLint*);
    ClearStencil clear_stencil = gl_proc<ClearStencil>("glClearBufferiv");
    GLint depth_target = 0, stencil_target = 0;
    GLfloat depth = -1.0f;
    GLubyte stencil = 0xff;
    bool seed = true;

    static void check_target(GLint& cached) {
        GLint draw = 0, read = 0;
        glGetIntegerv(draw_framebuffer_binding, &draw);
        glGetIntegerv(read_framebuffer_binding, &read);
        CHECK(draw != 0 && read == draw);
        if (cached != 0) {
            CHECK(cached == draw);
        }
        cached = draw;
    }

    static int stage(void* context, OpenDripHudLayer layer) {
        if (layer != OPENDRIP_HUD_ROWS) {
            return 1;
        }
        auto& fixture = *static_cast<LayerClearFixture*>(context);
        check_target(fixture.depth_target);
        if (fixture.seed) {
            fixture.clear_depth(GL_DEPTH, 0, &seed_depth);
        }
        glReadPixels(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &fixture.depth);
        return 1;
    }

    static int effect(void* context) {
        auto& fixture = *static_cast<LayerClearFixture*>(context);
        check_target(fixture.stencil_target);
        if (fixture.seed) {
            fixture.clear_stencil(GL_STENCIL, 0, &seed_stencil);
        }
        glReadPixels(0, 0, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &fixture.stencil);
        return 1;
    }
};

void test_layer_clear_masks(OpenDripHudGl* renderer) {
    constexpr GLenum stencil_back_writemask = 0x8CA5;
    constexpr GLint clear_stencil = 0x5c;
    const auto stencil_mask = gl_proc<void (APIENTRY*)(GLenum, GLuint)>("glStencilMaskSeparate");
    GLboolean previous_depth = GL_FALSE;
    GLint previous_front = 0, previous_back = 0, previous_clear = 0;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &previous_depth);
    glGetIntegerv(GL_STENCIL_WRITEMASK, &previous_front);
    glGetIntegerv(stencil_back_writemask, &previous_back);
    glGetIntegerv(GL_STENCIL_CLEAR_VALUE, &previous_clear);
    glClearStencil(clear_stencil);

    LayerClearFixture fixture;
    const struct {
        GLboolean depth_mask;
        GLint front_mask;
        GLint back_mask;
        GLfloat depth;
        GLubyte stencil;
    } cases[]{
        {GL_TRUE,  0xff, 0xff, LayerClearFixture::seed_depth, LayerClearFixture::seed_stencil},
        {GL_FALSE, 0x00, 0xff, LayerClearFixture::seed_depth, LayerClearFixture::seed_stencil},
        {GL_FALSE, 0x0f, 0xf0, LayerClearFixture::seed_depth, 0xac},
        {GL_TRUE,  0xff, 0xff, 1.0f, clear_stencil},
    };
    uint64_t time = 10000;
    for (const auto& test : cases) {
        glDepthMask(test.depth_mask);
        stencil_mask(GL_FRONT, test.front_mask);
        stencil_mask(GL_BACK, test.back_mask);
        fixture.depth = -1.0f;
        fixture.stencil = 0xff;
        const OpenDripHudGlFrameV1 frame{sizeof(frame), time, 0, 0, &fixture,
                                        LayerClearFixture::stage, nullptr, LayerClearFixture::effect};
        CHECK(opendrip_hud_gl_draw_frame(renderer, &frame) == OPENDRIP_OK);
        const bool depth_matches = std::abs(fixture.depth - test.depth) < 1e-6f;
        if (!depth_matches || fixture.stencil != test.stencil) {
            std::fprintf(stderr, "HUD refresh %llu cleared depth to %.6f (expected %.6f) and stencil to 0x%02x (expected 0x%02x)\n",
                         static_cast<unsigned long long>(time), fixture.depth, test.depth,
                         static_cast<unsigned>(fixture.stencil), static_cast<unsigned>(test.stencil));
            CHECK(depth_matches && fixture.stencil == test.stencil);
        }

        GLboolean depth_mask = GL_FALSE;
        GLint front = 0, back = 0, stencil_value = 0;
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_mask);
        glGetIntegerv(GL_STENCIL_WRITEMASK, &front);
        glGetIntegerv(stencil_back_writemask, &back);
        glGetIntegerv(GL_STENCIL_CLEAR_VALUE, &stencil_value);
        CHECK(depth_mask == test.depth_mask && front == test.front_mask && back == test.back_mask);
        CHECK(stencil_value == clear_stencil);
        CHECK(glGetError() == GL_NO_ERROR);
        fixture.seed = false;
        time += 100;
    }

    glDepthMask(previous_depth);
    stencil_mask(GL_FRONT, previous_front);
    stencil_mask(GL_BACK, previous_back);
    glClearStencil(previous_clear);
}

}

int main() {
    CHECK(opendrip_hud_gl_create() == nullptr);
    WglSurface surface;
    CHECK(surface.open(width, height));
    const auto* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    CHECK(version != nullptr);
    std::printf("OpenGL %s\n", version);
    if (version[0] < '3' || (version[0] == '3' && version[2] < '3')) {
        std::puts("The fixture requires an OpenGL 3.3 or newer ICD");
        return 77;
    }
    test_shared_text_atlas(surface);
    glViewport(0, 0, width, height);
    glDisable(GL_DITHER);
    glReadBuffer(GL_BACK);

    using Generate = void (APIENTRY*)(GLsizei, GLuint*);
    using Delete = void (APIENTRY*)(GLsizei, const GLuint*);
    using BindVAO = void (APIENTRY*)(GLuint);
    using BindBuffer = void (APIENTRY*)(GLenum, GLuint);
    using Blend = void (APIENTRY*)(GLenum, GLenum, GLenum, GLenum);
    using IndexedBlend = void (APIENTRY*)(GLuint, GLenum, GLenum, GLenum, GLenum);
    using IndexedGet = void (APIENTRY*)(GLenum, GLuint, GLint*);
    using IndexedEnable = void (APIENTRY*)(GLenum, GLuint);
    using IndexedIsEnabled = GLboolean (APIENTRY*)(GLenum, GLuint);
    const auto blend = gl_proc<Blend>("glBlendFuncSeparate");
    const bool checks_indexed_factors = version[0] >= '4';
    GLuint vao = 0;
    GLuint array = 0;
    GLuint indices = 0;
    gl_proc<Generate>("glGenVertexArrays")(1, &vao);
    gl_proc<Generate>("glGenBuffers")(1, &array);
    gl_proc<Generate>("glGenBuffers")(1, &indices);
    gl_proc<BindVAO>("glBindVertexArray")(vao);
    gl_proc<BindBuffer>("glBindBuffer")(array_buffer, array);
    gl_proc<BindBuffer>("glBindBuffer")(element_buffer, indices);
    glDisable(GL_BLEND);
    blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
    gl_proc<void (APIENTRY*)(GLenum, GLenum)>("glBlendEquationSeparate")(subtract, reverse_subtract);
    gl_proc<IndexedEnable>("glEnablei")(GL_BLEND, 1);
    if (checks_indexed_factors) {
        gl_proc<IndexedBlend>("glBlendFuncSeparatei")(1, GL_ZERO, GL_ONE, GL_ONE, GL_ONE);
        gl_proc<void (APIENTRY*)(GLuint, GLenum, GLenum)>("glBlendEquationSeparatei")(1, reverse_subtract, subtract);
    }

    const auto expect = [](GLenum state, GLuint expected) {
        GLint value = -1;
        glGetIntegerv(state, &value);
        CHECK(static_cast<GLuint>(value) == expected);
    };
    const auto check_state = [&] {
        expect(vao_binding, vao);
        expect(array_buffer_binding, array);
        expect(element_buffer_binding, indices);
        expect(blend_src_rgb, GL_SRC_ALPHA);
        expect(blend_dst_rgb, GL_ONE_MINUS_SRC_ALPHA);
        expect(blend_src_alpha, GL_ONE);
        expect(blend_dst_alpha, GL_ZERO);
        expect(blend_equation_rgb, subtract);
        expect(blend_equation_alpha, reverse_subtract);
        const auto enabled = gl_proc<IndexedIsEnabled>("glIsEnabledi");
        CHECK(!enabled(GL_BLEND, 0));
        CHECK(enabled(GL_BLEND, 1));
        if (checks_indexed_factors) {
            const auto indexed_get = gl_proc<IndexedGet>("glGetIntegeri_v");
            GLint other = -1;
            indexed_get(blend_src_rgb, 1, &other);
            CHECK(other == GL_ZERO);
            indexed_get(blend_dst_rgb, 1, &other);
            CHECK(other == GL_ONE);
            indexed_get(blend_equation_rgb, 1, &other);
            CHECK(other == reverse_subtract);
            indexed_get(blend_equation_alpha, 1, &other);
            CHECK(other == subtract);
        }
        CHECK(glGetError() == GL_NO_ERROR);
    };

    auto* renderer = opendrip_hud_gl_create();
    CHECK(renderer != nullptr);
    check_state();
    const std::array<OpenDripHudRow, 6> rows{{
        {8.5f, 4.25f, 28, 23, 7, 1, 1, 0},
        {22.25f, 21.5f, 24, 21, 8, 0, 1, 0},
        {52, 34, 12, 14, 2, 1, 0, 0},
        {58, 8, 12, 10, 0, 0, 1, 1},
        {-9, 39, 16, 9, 0, 1, 1, 0},
        {81, 5, 14, 17, 0, 0, 1, 0},
    }};
    OpenDripHudMaskV1 mask{sizeof(OpenDripHudMaskV1), 0, width, height, rows.data(), rows.size(),
                          {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, shift_x, shift_y, 0, 1}};
    const double projection[16]{2.0 / width, 0, 0, 0, 0, -2.0 / height, 0, 0,
                                0, 0, 1, 0, -1, 1, 0, 1};
    const auto clear = [] {
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
    };
    std::array<GLubyte, width * height * 4> pixels{};
    const auto read_pixels = [&] {
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    };
    const auto check_color_write_mask = [&](const auto& reference, const auto& reset, const auto& draw) {
        using Mask = std::array<GLboolean, 4>;
        const auto set = gl_proc<void (APIENTRY*)(GLuint, GLboolean, GLboolean, GLboolean, GLboolean)>("glColorMaski");
        const auto query = gl_proc<void (APIENTRY*)(GLenum, GLuint, GLboolean*)>("glGetBooleani_v");
        const auto set_mask = [&](GLuint index, const Mask& mask) { set(index, mask[0], mask[1], mask[2], mask[3]); };
        const auto mask_at = [&](GLuint index) {
            Mask mask{};
            query(GL_COLOR_WRITEMASK, index, mask.data());
            return mask;
        };
        const auto primary = mask_at(0);
        const auto secondary = mask_at(1);
        const Mask all{GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
        const Mask mixed_secondary{GL_FALSE, GL_TRUE, GL_TRUE, GL_FALSE};
        set_mask(1, mixed_secondary);
        for (const Mask mask : {Mask{GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE}, Mask{GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE}}) {
            set_mask(0, all);
            reset();
            read_pixels();
            const auto background = pixels;
            set_mask(0, mask);
            draw();
            CHECK(mask_at(0) == mask && mask_at(1) == mixed_secondary);
            read_pixels();
            bool blocked_write = false;
            for (size_t index = 0; index < pixels.size(); ++index) {
                const bool enabled = mask[index % mask.size()] != GL_FALSE;
                blocked_write |= !enabled && reference[index] != background[index];
                CHECK(pixels[index] == (enabled ? reference[index] : background[index]));
            }
            CHECK(blocked_write);
        }
        set_mask(0, primary);
        set_mask(1, secondary);
        check_state();
    };
    for (const uint8_t variant : {0, 1}) {
        mask.variant = variant;
        clear();
        CHECK(opendrip_hud_gl_draw_mask(renderer, &mask, projection) == OPENDRIP_OK);
        check_state();
        read_pixels();
        int lit = 0;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                double expected = 0;
                // Final row is rejected by the sample's viewport check.
                for (size_t index = 0; index < rows.size() - 1; ++index) {
                    const auto& row = rows[index];
                    if (!row.post_color && (variant || row.ordinary_mask)) {
                        expected += coverage(row, x + 0.5 - shift_x, height - y - 0.5 - shift_y);
                    }
                }
                const int quantized = static_cast<int>(std::lround(std::min(1.0, expected) * 255));
                const auto pixel = pixels.begin() + (y * width + x) * 4;
                for (int channel = 0; channel < 4; ++channel) {
                    const int actual = pixel[channel];
                    if (std::abs(actual - quantized) > 2) {
                        std::fprintf(stderr, "pixel %d,%d, channel %d, variant %u: %d instead of %d\n", x, y,
                                     channel, static_cast<unsigned>(variant), actual, quantized);
                        return 1;
                    }
                }
                lit += *pixel != 0;
            }
        }
        CHECK(lit > 1000);
    }

    std::array<OpenDripHudRow, 129> overflow;
    overflow.fill(rows[0]);
    mask.rows = overflow.data();
    mask.row_count = overflow.size();
    clear();
    CHECK(opendrip_hud_gl_draw_mask(renderer, &mask, projection) == OPENDRIP_HOST_FAILURE);
    check_state();
    read_pixels();
    CHECK(std::all_of(pixels.begin(), pixels.end(), [](GLubyte pixel) { return pixel == 0; }));
    mask.row_count = 128;
    CHECK(opendrip_hud_gl_draw_mask(renderer, &mask, projection) == OPENDRIP_OK);
    check_state();

    const OpenDripHudModule modules[]{
        {1, 0, 0, 1, 1, "Longer", nullptr, "x", nullptr, 0, 0},
        {2, 0, 375, 0, 1, "Tiny", nullptr, nullptr, nullptr, 0, 0},
        {3, 1, 0, 1, 1, "Hidden", nullptr, nullptr, nullptr, 0, 0},
        {4, 0, 0, 1, 0, "Unlisted", nullptr, nullptr, nullptr, 0, 0},
    };
    const OpenDripHudListV1 list{sizeof(OpenDripHudListV1), 2, 500, 58, 1, 0xff2277bb, 1, 0, 1, 0,
                                 modules, std::size(modules)};
    const OpenDripHudListFontV1 list_font{
        sizeof(OpenDripHudListFontV1), nullptr,
        [](void*, const char* text, float) { return static_cast<float>(std::strlen(text)) * 4.0f; },
        [](void*, float size) { return size; },
    };
    std::array<OpenDripHudListRow, std::size(modules)> list_rows;
    OpenDripHudListExtent extent;
    CHECK(opendrip_build_hud_list(&list, &list_font, list_rows.data(), list_rows.size(), &extent) == OPENDRIP_OK);
    CHECK(extent.row_count == 2 && extent.height == 21.5f);
    CHECK(list_rows[0].module_id == 1 && list_rows[0].text_count == 2);
    CHECK(list_rows[1].module_id == 2 && list_rows[1].text_count == 1);
    const OpenDripHudRow list_masks[]{list_rows[0].mask, list_rows[1].mask};
    OpenDripHudMaskV1 list_mask{sizeof(OpenDripHudMaskV1), 1, width, height, list_masks, std::size(list_masks),
                               {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};

    GLuint texture = 0;
    GLuint sampler = 0;
    GLuint unpack = 0;
    const auto select_texture = gl_proc<void (APIENTRY*)(GLenum)>("glActiveTexture");
    const auto bind_sampler = gl_proc<void (APIENTRY*)(GLuint, GLuint)>("glBindSampler");
    const auto bind_buffer = gl_proc<BindBuffer>("glBindBuffer");
    select_texture(texture0 + 4);
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    gl_proc<Generate>("glGenSamplers")(1, &sampler);
    bind_sampler(4, sampler);
    select_texture(texture0 + 2);
    gl_proc<Generate>("glGenBuffers")(1, &unpack);
    bind_buffer(pixel_unpack_buffer, unpack);

    struct BackgroundCase {
        std::array<GLint, 4> viewport;
        int32_t mode;
        uint8_t effects;
        uint8_t variant;
        size_t row_count;
        double opacity;
    };
    const BackgroundCase backgrounds[]{
        {{0, 0, width, height}, 1, 0, 1, 2, 0.75},
        {{7, 6, 68, 50}, 0, 1, 1, 2, 0.5},
        {{7, 6, 68, 50}, 0, 0, 1, 2, 0.65},
        {{7, 6, 68, 50}, 0, 0, 0, 2, 0.65},
        {{0, 0, width, height}, 0, 0, 1, 0, 0.65},
    };
    constexpr std::array<int, 4> base{102, 76, 51, 128};
    for (const auto& background : backgrounds) {
        const auto [left, bottom, w, h] = background.viewport;
        glViewport(left, bottom, w, h);
        glClearColor(base[0] / 255.0f, base[1] / 255.0f, base[2] / 255.0f, base[3] / 255.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        list_mask.variant = background.variant;
        list_mask.row_count = background.row_count;
        list_mask.viewport_width = static_cast<float>(w);
        list_mask.viewport_height = static_cast<float>(h);
        const double list_projection[16]{2.0 / w, 0, 0, 0, 0, -2.0 / h, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
        CHECK(opendrip_hud_gl_draw_background(renderer, &list_mask, list_projection, background.mode,
                                               background.effects) == OPENDRIP_OK);
        std::array<GLint, 4> restored_viewport{};
        glGetIntegerv(GL_VIEWPORT, restored_viewport.data());
        CHECK(restored_viewport == background.viewport);
        expect(active_texture, texture0 + 2);
        expect(pixel_unpack_binding, unpack);
        select_texture(texture0 + 4);
        expect(GL_TEXTURE_BINDING_2D, texture);
        expect(sampler_binding, sampler);
        select_texture(texture0 + 2);
        check_state();
        read_pixels();
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                double amount = 0;
                if (background.variant && background.row_count && x >= left && x < left + w &&
                    y >= bottom && y < bottom + h) {
                    for (const auto& row : list_masks) {
                        amount += coverage(row, x - left + 0.5, bottom + h - y - 0.5);
                    }
                }
                amount = std::min(amount, 1.0);
                const auto pixel = pixels.begin() + (y * width + x) * 4;
                for (int channel = 0; channel < 4; ++channel) {
                    const double tint = channel == 3 ? background.opacity : 0.05;
                    const auto expected = std::lround(base[channel] * (1.0 - background.opacity * amount) +
                                                      tint * 255.0 * amount);
                    if (std::abs(pixel[channel] - expected) > 2) {
                        std::fprintf(stderr, "background %d,%d, channel %d, alpha %.2f: %d instead of %ld\n",
                                     x, y, channel, background.opacity, pixel[channel], expected);
                        return 1;
                    }
                }
            }
        }
    }

    constexpr int left = 7, bottom = 6, w = 68, h = 50;
    const OpenDripHudRow color_rows[]{
        {8.5f, 4.25f, 40, 27, 7, 1, 1, 0},
        {12.25f, 6, 28, 24, 7, 1, 0, 1},
        {22.5f, 9.75f, 28, 23, 8, 0, 1, 1},
        {70, 6, 12, 12, 0, 0, 1, 1},
    };
    const OpenDripHudColor colors[]{
        {1, 0, 1, 1},
        {0.25f, 0.1f, 0.0f, 0.5f},
        {0.0f, 0.15f, 0.5f, 0.75f},
        {0, 1, 1, 1},
    };
    const OpenDripHudMaskV1 color_mask{sizeof(OpenDripHudMaskV1), 0, w, h, color_rows, std::size(color_rows),
                                      {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, shift_x, shift_y, 0, 1}};
    const double color_projection[16]{2.0 / w, 0, 0, 0, 0, -2.0 / h, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
    glViewport(left, bottom, w, h);
    clear();
    CHECK(opendrip_hud_gl_draw_background(renderer, &color_mask, color_projection, 1, 0) == OPENDRIP_OK);
    read_pixels();
    const auto background_pixels = pixels;
    CHECK(opendrip_hud_gl_draw_post_colors(renderer, &color_mask, nullptr, color_projection) == OPENDRIP_INVALID_ARGUMENT);
    CHECK(opendrip_hud_gl_draw_post_colors(renderer, &color_mask, colors, color_projection) == OPENDRIP_OK);
    check_state();
    read_pixels();
    int overlap = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int offset = (y * width + x) * 4;
            std::array<double, 4> expected{};
            std::copy_n(background_pixels.begin() + offset, 4, expected.begin());
            if (x >= left && x < left + w && y >= bottom && y < bottom + h) {
                const double local_x = x - left + 0.5 - shift_x;
                const double local_y = bottom + h - y - 0.5 - shift_y;
                const std::array amounts{coverage(color_rows[1], local_x, local_y),
                                         coverage(color_rows[2], local_x, local_y)};
                overlap += amounts[0] == 1 && amounts[1] == 1 && expected[3] > 0;
                for (size_t index = 0; index < amounts.size(); ++index) {
                    const auto& color = colors[index + 1];
                    const std::array rgba{color.red, color.green, color.blue, color.alpha};
                    const double amount = amounts[index];
                    for (size_t channel = 0; channel < expected.size(); ++channel) {
                        expected[channel] = std::lround(expected[channel] * (1.0 - color.alpha * amount) +
                                                        rgba[channel] * 255.0 * amount);
                    }
                }
            }
            for (size_t channel = 0; channel < expected.size(); ++channel) {
                CHECK(std::abs(pixels[offset + channel] - expected[channel]) <= 2);
            }
        }
    }
    CHECK(overlap > 100);
    const auto post_color_reference = pixels;
    check_color_write_mask(post_color_reference, [&] {
        clear();
        CHECK(opendrip_hud_gl_draw_background(renderer, &color_mask, color_projection, 1, 0) == OPENDRIP_OK);
    }, [&] {
        CHECK(opendrip_hud_gl_draw_post_colors(renderer, &color_mask, colors, color_projection) == OPENDRIP_OK);
    });

    OpenDripHudNotice notice{nullptr, "Local notice", 1000, 1500, 2500, 24, 0, 0x3472a2e5, ' ', 0};
    const OpenDripHudNoticesV1 notices{sizeof(OpenDripHudNoticesV1), 1500, w, h, 8, {}, &notice, 1};
    OpenDripHudNoticeRows notice_rows;
    size_t notice_count = 0;
    CHECK(opendrip_build_hud_notices(&notices, &notice_rows, 1, &notice_count) == OPENDRIP_OK);
    CHECK(notice_count == 1);
    const OpenDripHudRow notice_geometry[]{notice_rows.background, notice_rows.progress};
    const OpenDripHudColor notice_colors[]{{}, notice_rows.progress_color};
    const OpenDripHudMaskV1 notice_mask{sizeof(OpenDripHudMaskV1), 0, w, h, notice_geometry, std::size(notice_geometry),
                                       {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
    clear();
    CHECK(opendrip_hud_gl_draw_background(renderer, &notice_mask, color_projection, 1, 0) == OPENDRIP_OK);
    CHECK(opendrip_hud_gl_draw_post_colors(renderer, &notice_mask, notice_colors, color_projection) == OPENDRIP_OK);
    check_state();
    read_pixels();
    const auto pixel_at = [&](int x, int y) { return pixels.data() + ((bottom + h - 1 - y) * width + left + x) * 4; };
    const auto* panel = pixel_at(40, 20);
    const auto* bar = pixel_at(40, 36);
    CHECK(std::abs(panel[1] - 13) <= 1 && std::abs(panel[3] - 191) <= 1);
    CHECK(bar[0] == 0 && bar[1] == 255 && bar[2] == 0 && bar[3] == 255);

    constexpr int scene_width = 17, scene_height = 13;
    std::array<GLubyte, scene_width * scene_height * 4> input_pixels{};
    BlurImage scene{scene_width, scene_height, {}};
    for (int y = 0; y < scene_height; ++y) {
        for (int x = 0; x < scene_width; ++x) {
            const std::array color{8 * x, y * y, (x * y * 5) % 128, 160 + (x + y) % 7 * 10};
            const int offset = (y * scene_width + x) * 4;
            for (size_t channel = 0; channel < color.size(); ++channel) {
                input_pixels[offset + channel] = static_cast<GLubyte>(color[channel]);
            }
            scene.pixels.push_back({color[0] / 255.0, color[1] / 255.0, color[2] / 255.0, color[3] / 255.0});
        }
    }
    GLuint scene_texture = 0;
    glGenTextures(1, &scene_texture);
    glBindTexture(GL_TEXTURE_2D, scene_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812F);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812F);
    bind_buffer(pixel_unpack_buffer, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, scene_width, scene_height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 input_pixels.data());
    bind_buffer(pixel_unpack_buffer, unpack);
    struct BlurCase { int left, bottom, width, height, passes; };
    const BlurCase blur_cases[]{
        {7, 9, 52, 47, 0}, {7, 9, 52, 47, 1}, {7, 9, 52, 47, 2},
        {4, 8, 67, 53, 3}, {7, 9, 52, 47, 2},
    };
    constexpr float scale = 1.33f;
    CHECK(opendrip_hud_gl_draw_blur(renderer, 0, 1, scale) == OPENDRIP_INVALID_ARGUMENT);
    CHECK(opendrip_hud_gl_draw_blur(renderer, scene_texture, 129, scale) == OPENDRIP_INVALID_ARGUMENT);
    const auto enable_draw_blend = gl_proc<IndexedEnable>("glEnablei");
    const auto disable_draw_blend = gl_proc<IndexedEnable>("glDisablei");
    const auto blend_enabled = gl_proc<IndexedIsEnabled>("glIsEnabledi");
    for (const auto& test : blur_cases) {
        glViewport(test.left, test.bottom, test.width, test.height);
        glClearColor(base[0] / 255.0f, base[1] / 255.0f, base[2] / 255.0f, base[3] / 255.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        const bool previous_blend = test.passes != 1;
        if (previous_blend) {
            enable_draw_blend(GL_BLEND, 0);
        }
        CHECK(opendrip_hud_gl_draw_blur(renderer, scene_texture, test.passes, scale) == OPENDRIP_OK);
        CHECK(static_cast<bool>(blend_enabled(GL_BLEND, 0)) == previous_blend);
        CHECK(blend_enabled(GL_BLEND, 1));
        disable_draw_blend(GL_BLEND, 0);
        check_state();
        std::array<GLint, 4> viewport{};
        glGetIntegerv(GL_VIEWPORT, viewport.data());
        CHECK((viewport == std::array{test.left, test.bottom, test.width, test.height}));
        expect(active_texture, texture0 + 2);
        expect(pixel_unpack_binding, unpack);
        expect(GL_TEXTURE_BINDING_2D, scene_texture);
        select_texture(texture0 + 4);
        expect(GL_TEXTURE_BINDING_2D, texture);
        expect(sampler_binding, sampler);
        select_texture(texture0 + 2);

        BlurImage filtered = scene;
        if (test.passes) {
            const int reduced_width = (test.width / 2) * 3 / 4;
            const int reduced_height = (test.height / 2) * 3 / 4;
            for (int level = 0; level < test.passes; ++level) {
                filtered = reference_blur(filtered, reduced_width, reduced_height, scale, level, true);
            }
            for (int level = test.passes - 1; level > 0; --level) {
                filtered = reference_blur(filtered, reduced_width, reduced_height, scale, level, false);
            }
            filtered = reference_blur(filtered, test.width, test.height, scale, test.passes > 1, false);
        }
        read_pixels();
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                Rgba color{};
                if (test.passes && x >= test.left && x < test.left + test.width &&
                    y >= test.bottom && y < test.bottom + test.height) {
                    color = filtered.pixels[(y - test.bottom) * test.width + x - test.left];
                }
                const auto pixel = pixels.begin() + (y * width + x) * 4;
                for (size_t channel = 0; channel < color.size(); ++channel) {
                    const auto expected = std::lround(base[channel] * (1.0 - color[3]) + color[channel] * 255.0);
                    CHECK(std::abs(pixel[channel] - expected) <= 2);
                }
            }
        }
    }
    const auto bind_framebuffer = gl_proc<void (APIENTRY*)(GLenum, GLuint)>("glBindFramebuffer");
    GLuint host_read_framebuffer = 0;
    gl_proc<Generate>("glGenFramebuffers")(1, &host_read_framebuffer);
    CHECK(host_read_framebuffer != 0);
    bind_framebuffer(read_framebuffer, host_read_framebuffer);
    gl_proc<void (APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint)>("glFramebufferTexture2D")(
        read_framebuffer, color_attachment0, GL_TEXTURE_2D, scene_texture, 0);
    glReadBuffer(color_attachment0);
    CHECK(opendrip_hud_gl_draw_blur(renderer, scene_texture, 1, scale) == OPENDRIP_OK);
    expect(read_framebuffer_binding, host_read_framebuffer);
    expect(draw_framebuffer_binding, 0);
    check_state();
    CachedFixture cached;
    const auto stencil_mask = gl_proc<void (APIENTRY*)(GLenum, GLuint)>("glStencilMaskSeparate");
    glDepthMask(GL_FALSE);
    stencil_mask(GL_FRONT, 0x35);
    stencil_mask(GL_BACK, 0x5a);
    const Rgba clear_pixel{base[0] / 255.0, base[1] / 255.0, base[2] / 255.0, base[3] / 255.0};
    const Rgba combined_pixel = blend_pixel(CachedFixture::combined, CachedFixture::rows);
    const Rgba single_pixel = blend_pixel(blend_pixel(clear_pixel, CachedFixture::elements), combined_pixel);
    const auto layered_pixel = [&](const Rgba& previous_combined) {
        const Rgba blur_pixel = blend_pixel(blend_pixel(CachedFixture::elements, previous_combined),
                                           CachedFixture::foreground);
        Rgba pixel = blend_pixel(clear_pixel, CachedFixture::elements, true);
        pixel = blend_pixel(pixel, CachedFixture::scene, true);
        pixel = blend_pixel(pixel, blur_pixel, true);
        pixel = blend_pixel(pixel, CachedFixture::foreground, true);
        return blend_pixel(pixel, combined_pixel);
    };
    struct CachedCase {
        uint64_t time;
        int mode;
        int left;
        int width;
        int stages;
        int texts;
        int effects;
        bool alpha_test;
        Rgba expected;
    };
    const CachedCase cached_cases[]{
        {100, 1, 0, 60, 3, 2, 0, true, single_pixel},
        {100, 1, 4, 60, 3, 2, 0, false, single_pixel},
        {100, 1, 4, 61, 3, 2, 0, true, single_pixel},
        {1200, 0, 7, 60, 6, 4, 1, true, layered_pixel(combined_pixel)},
        {1200, 0, 3, 67, 6, 4, 1, false, clear_pixel},
        {2300, 0, 3, 67, 9, 6, 2, false, layered_pixel({})},
        {3400, 0, 3, 67, 12, 8, 3, true, layered_pixel(combined_pixel)},
    };
    glAlphaFunc(GL_NEVER, 0.25f);
    for (const auto& test : cached_cases) {
        test.alpha_test ? glEnable(GL_ALPHA_TEST) : glDisable(GL_ALPHA_TEST);
        bind_framebuffer(read_framebuffer, host_read_framebuffer);
        cached.width = test.width;
        cached.height = h;
        glViewport(test.left, bottom, test.width, h);
        glClearColor(static_cast<float>(clear_pixel[0]), static_cast<float>(clear_pixel[1]),
                     static_cast<float>(clear_pixel[2]), static_cast<float>(clear_pixel[3]));
        glClear(GL_COLOR_BUFFER_BIT);
        const OpenDripHudGlFrameV1 frame{sizeof(frame), test.time, test.mode, 1, &cached,
                                        CachedFixture::stage, CachedFixture::text, CachedFixture::effect};
        CHECK(opendrip_hud_gl_draw_frame(renderer, &frame) == OPENDRIP_OK);
        CHECK(cached.stages == test.stages && cached.texts == test.texts && cached.effects == test.effects);
        CHECK((glIsEnabled(GL_ALPHA_TEST) != GL_FALSE) == test.alpha_test);
        expect(GL_ALPHA_TEST_FUNC, GL_NEVER);
        GLfloat alpha_reference = 0.0f;
        glGetFloatv(GL_ALPHA_TEST_REF, &alpha_reference);
        CHECK(alpha_reference == 0.25f);
        expect(read_framebuffer_binding, host_read_framebuffer);
        expect(draw_framebuffer_binding, 0);
        bind_framebuffer(read_framebuffer, 0);
        expect(GL_DEPTH_WRITEMASK, GL_FALSE);
        expect(GL_STENCIL_WRITEMASK, 0x35);
        expect(0x8CA5, 0x5a);
        check_state();
        read_pixels();
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const bool inside = x >= test.left && x < test.left + test.width && y >= bottom && y < bottom + h;
                const auto& expected = inside ? test.expected : clear_pixel;
                const auto pixel = pixels.begin() + (y * width + x) * 4;
                for (size_t channel = 0; channel < expected.size(); ++channel) {
                    const auto wanted = std::lround(expected[channel] * 255.0);
                    if (std::abs(pixel[channel] - wanted) > 2) {
                        std::fprintf(stderr, "cached frame %llu at (%d,%d), channel %zu: %d instead of %ld\n",
                                     static_cast<unsigned long long>(test.time), x, y, channel, pixel[channel], wanted);
                        return 1;
                    }
                }
            }
        }
    }
    const auto warm_reference = pixels;
    const auto& warm = cached_cases[std::size(cached_cases) - 1];
    const OpenDripHudGlFrameV1 warm_frame{sizeof(warm_frame), warm.time, warm.mode, 1, &cached,
                                         CachedFixture::stage, CachedFixture::text, CachedFixture::effect};
    check_color_write_mask(warm_reference, [&] {
        glClearColor(static_cast<float>(clear_pixel[0]), static_cast<float>(clear_pixel[1]),
                     static_cast<float>(clear_pixel[2]), static_cast<float>(clear_pixel[3]));
        glClear(GL_COLOR_BUFFER_BIT);
    }, [&] {
        CHECK(opendrip_hud_gl_draw_frame(renderer, &warm_frame) == OPENDRIP_OK);
        CHECK(cached.stages == warm.stages && cached.texts == warm.texts && cached.effects == warm.effects);
    });
    glDisable(GL_ALPHA_TEST);
    uint64_t background_time = 3600;
    for (const auto& viewport : {std::array<GLint, 4>{0, 0, 30, 24}, std::array<GLint, 4>{2, 3, 17, 13}}) {
        FrameBackgroundFixture background{renderer, host_read_framebuffer, viewport, {}};
        clear();
        background.draw();
        background.reference = background.pixels();
        bind_framebuffer(read_framebuffer, host_read_framebuffer);
        glViewport(0, 0, 60, 48);
        const OpenDripHudGlFrameV1 frame{sizeof(frame), background_time, 1, 0, &background,
                                        FrameBackgroundFixture::stage, nullptr, nullptr};
        CHECK(opendrip_hud_gl_draw_frame(renderer, &frame) == OPENDRIP_OK);
        CHECK(background.rendered);
        expect(read_framebuffer_binding, host_read_framebuffer);
        expect(draw_framebuffer_binding, 0);
        bind_framebuffer(read_framebuffer, 0);
        check_state();
        background_time += 200;
    }
    gl_proc<Delete>("glDeleteFramebuffers")(1, &host_read_framebuffer);
    glDeleteTextures(1, &scene_texture);
    test_scene_effect(renderer, clear_pixel);
    test_indexed_raster_state(renderer);
    test_layer_clear_masks(renderer);
    check_state();

    CHECK(wglMakeCurrent(nullptr, nullptr));
    CHECK(opendrip_hud_gl_draw_mask(renderer, &mask, projection) == OPENDRIP_HOST_FAILURE);
    CHECK(opendrip_hud_gl_draw_background(renderer, &list_mask, projection, 1, 0) == OPENDRIP_HOST_FAILURE);
    CHECK(opendrip_hud_gl_draw_post_colors(renderer, &color_mask, colors, color_projection) == OPENDRIP_HOST_FAILURE);
    CHECK(opendrip_hud_gl_draw_blur(renderer, 0, 1, scale) == OPENDRIP_HOST_FAILURE);
    CHECK(opendrip_hud_gl_destroy(renderer) == OPENDRIP_HOST_FAILURE);
    CHECK(surface.make_current());
    CHECK(opendrip_hud_gl_destroy(renderer) == OPENDRIP_OK);
    check_state();
    gl_proc<Delete>("glDeleteSamplers")(1, &sampler);
    glDeleteTextures(1, &texture);
    gl_proc<Delete>("glDeleteBuffers")(1, &unpack);
    gl_proc<Delete>("glDeleteVertexArrays")(1, &vao);
    gl_proc<Delete>("glDeleteBuffers")(1, &array);
    gl_proc<Delete>("glDeleteBuffers")(1, &indices);
    std::puts("HUD atlas lifecycle, mask, background, blur, cached layers, depth/stencil clears and post-color pixels passed");
}
