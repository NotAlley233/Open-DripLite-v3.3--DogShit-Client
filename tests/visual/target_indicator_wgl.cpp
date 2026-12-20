#include "../shared/wgl_surface.hpp"
#include "../../src/modules/visual/fireballs_warning.hpp"
#include "../../src/render/visual/target_indicator_gl.hpp"
#include "../../src/render/world_depth_gl.hpp"

#include <array>
#include <cstdint>
#include <iostream>

namespace {

constexpr GLint extent = 64;
constexpr GLint add = 0x8006, subtract = 0x800a, reverse_subtract = 0x800b;
constexpr std::array<double, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr std::array<double, 16> box_model{0.3, 0, 0, 0, 0, 0.3, 0, 0, 0, 0, 0.3, 0, 0, 0, 0, 1};

struct Case {
    bool pulse;
    GLint face, winding, rgb_equation, alpha_equation;
    bool visible;
};

template<class Function>
Function gl_proc(const char* name) {
    const auto address = wglGetProcAddress(name);
    const auto value = reinterpret_cast<std::intptr_t>(address);
    return value >= -1 && value <= 3 ? nullptr : reinterpret_cast<Function>(reinterpret_cast<void*>(address));
}

}

int main() {
    WglSurface surface;
    if (!surface.open(extent, extent, 24)) {
        return 77;
    }
    GLint major = 0, minor = 0;
    glGetIntegerv(0x821b, &major);
    glGetIntegerv(0x821c, &minor);
    if (major < 3 || (major == 3 && minor < 3)) {
        return 77;
    }
    const auto equations = gl_proc<void (APIENTRY*)(GLenum, GLenum)>("glBlendEquationSeparate");
    if (!equations) {
        return 77;
    }
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    const opendrip::AssociatedMarker pulse = opendrip::AssociatedMarkerPulse{{0, 0, 0}, 1, 1, {1, 0, 0}};
    const opendrip::AssociatedMarker box = opendrip::AssociatedMarkerBox{box_model, {1, 0, 0}};
    const std::array cases{
        Case{true, GL_FRONT_AND_BACK, GL_CCW, add, subtract, true},
        Case{true, GL_FRONT_AND_BACK, GL_CW, reverse_subtract, add, false},
        Case{false, GL_BACK, GL_CW, add, subtract, true},
        Case{false, GL_BACK, GL_CCW, add, subtract, false},
        Case{false, GL_FRONT, GL_CCW, add, reverse_subtract, true},
        Case{false, GL_FRONT_AND_BACK, GL_CW, add, subtract, false},
        Case{false, GL_BACK, GL_CW, reverse_subtract, add, false},
    };
    opendrip::AssociatedMarkerGl renderer;
    glViewport(0, 0, extent, extent);
    glReadBuffer(GL_BACK);
    glDisable(GL_DITHER);
    glClearColor(0, 0, 0, 0);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_NEVER);
    glDisable(GL_BLEND);
    glBlendFunc(GL_DST_COLOR, GL_ONE);

    for (std::size_t i = 0; i < cases.size(); ++i) {
        const auto& test = cases[i];
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        test.pulse ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
        glCullFace(test.face);
        glFrontFace(test.winding);
        equations(test.rgb_equation, test.alpha_equation);

        if (!renderer.draw(test.pulse ? pulse : box, camera)) {
            std::cerr << "Could not submit target marker case " << i << '\n';
            return 1;
        }
        std::array<GLubyte, 4> pixel{};
        const GLint y = test.pulse ? 3 * extent / 4 - 2 : extent / 2;
        glReadPixels(extent / 2, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
        const bool color_matches = test.visible ? pixel[0] > 40 : pixel[0] == 0;

        constexpr std::array<GLenum, 7> properties{
            GL_CULL_FACE_MODE, GL_FRONT_FACE, 0x8009, 0x883d, GL_BLEND_SRC, GL_BLEND_DST, GL_DEPTH_FUNC,
        };
        std::array<GLint, properties.size()> actual{};
        for (std::size_t property = 0; property < properties.size(); ++property) {
            glGetIntegerv(properties[property], &actual[property]);
        }
        const std::array<GLint, properties.size()> expected{
            test.face, test.winding, test.rgb_equation, test.alpha_equation, GL_DST_COLOR, GL_ONE, GL_NEVER,
        };
        if (!color_matches || actual != expected || glIsEnabled(GL_BLEND) || !glIsEnabled(GL_DEPTH_TEST) ||
            (glIsEnabled(GL_CULL_FACE) != GL_FALSE) != test.pulse || glGetError() != GL_NO_ERROR) {
            std::cerr << "Unexpected target marker case " << i << ", red " << static_cast<int>(pixel[0]) << '\n';
            return 2;
        }
    }
    std::cout << cases.size() << " target marker pixel and host state cases passed\n";

    for (const bool is_pulse : {true, false}) {
        const auto* shape = is_pulse ? "pulse" : "disc";
        const bool expected_cull = !is_pulse;
        const opendrip::WorldDepthState incoming{true, is_pulse ? GL_GREATER : GL_LESS, !is_pulse};
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(incoming.function);
        glDepthMask(incoming.write ? GL_TRUE : GL_FALSE);
        (expected_cull ? glDisable : glEnable)(GL_CULL_FACE);
        const opendrip::WorldRasterScope raster(incoming, !expected_cull);

        if (!renderer.draw(is_pulse ? pulse : box, camera)) {
            std::cerr << "Could not submit scoped target marker " << shape << '\n';
            return 4;
        }
        GLint depth_function = 0;
        GLboolean depth_write = GL_FALSE;
        glGetIntegerv(GL_DEPTH_FUNC, &depth_function);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
        const auto& depth = raster.depth();
        if (!depth || depth->test || depth->function != incoming.function || depth->write != incoming.write ||
            glIsEnabled(GL_DEPTH_TEST) || depth_function != incoming.function ||
            (depth_write == GL_TRUE) != incoming.write || (glIsEnabled(GL_CULL_FACE) == GL_TRUE) != expected_cull) {
            std::cerr << "Unexpected scoped target marker raster state for " << shape << '\n';
            return 5;
        }

        // Make the driver differ from the cache. Repeating the cached request should leave the driver value alone.
        (expected_cull ? glDisable : glEnable)(GL_CULL_FACE);
        opendrip::set_world_cull_test(expected_cull);
        if ((glIsEnabled(GL_CULL_FACE) == GL_TRUE) == expected_cull || glGetError() != GL_NO_ERROR) {
            std::cerr << "Unexpected scoped target marker cull cache for " << shape << '\n';
            return 6;
        }
    }
    std::cout << "2 scoped target marker raster state cases passed\n";

    const auto blend_factors = gl_proc<void (APIENTRY*)(GLenum, GLenum, GLenum, GLenum)>("glBlendFuncSeparate");
    const auto indexed_enabled = gl_proc<GLboolean (APIENTRY*)(GLenum, GLuint)>("glIsEnabledi");
    const auto indexed_get = gl_proc<void (APIENTRY*)(GLenum, GLuint, GLint*)>("glGetIntegeri_v");
    const auto indexed_equations = gl_proc<void (APIENTRY*)(GLuint, GLenum, GLenum)>("glBlendEquationSeparatei");
    if (!blend_factors || !indexed_enabled) {
        return 77;
    }
    const bool indexed_factors = major >= 4 && indexed_get && indexed_equations;
    constexpr std::array<GLenum, 6> blend_properties{0x80c9, 0x80c8, 0x80cb, 0x80ca, 0x8009, 0x883d};
    const auto read_blend = [&](GLuint buffer) {
        std::array<GLint, blend_properties.size()> state{};
        for (std::size_t i = 0; i < blend_properties.size(); ++i) {
            if (buffer == 0) {
                glGetIntegerv(blend_properties[i], &state[i]);
            } else {
                indexed_get(blend_properties[i], buffer, &state[i]);
            }
        }
        return state;
    };

    for (const bool is_pulse : {true, false}) {
        const auto* shape = is_pulse ? "pulse" : "disc";
        const GLint source = is_pulse ? GL_SRC_ALPHA : GL_ONE;
        glDisable(GL_BLEND);
        blend_factors(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ZERO);
        equations(add, subtract);
        if (indexed_factors) {
            indexed_equations(1, reverse_subtract, add);
        }
        const opendrip::WorldRasterScope raster(std::nullopt, std::nullopt, false);
        if (!renderer.draw(is_pulse ? pulse : box, camera)) {
            std::cerr << "Could not submit blend-scoped target marker " << shape << '\n';
            return 7;
        }
        const auto& blend = raster.blend();
        const std::array<GLint, blend_properties.size()> expected{
            source, GL_ONE_MINUS_SRC_ALPHA, source, GL_ONE_MINUS_SRC_ALPHA, add, subtract,
        };
        if (!blend || !blend->enabled || blend->source != source || blend->destination != GL_ONE_MINUS_SRC_ALPHA ||
            !glIsEnabled(GL_BLEND) || !indexed_enabled(GL_BLEND, 1) || read_blend(0) != expected) {
            std::cerr << "Unexpected scoped target marker blend state for " << shape << '\n';
            return 8;
        }
        if (indexed_factors) {
            auto expected_indexed = expected;
            expected_indexed[4] = reverse_subtract;
            expected_indexed[5] = add;
            if (read_blend(1) != expected_indexed) {
                std::cerr << "Unexpected scoped target marker blend state on draw buffer 1 for " << shape << '\n';
                return 9;
            }
        }
        if (is_pulse) {
            glDisable(GL_BLEND);
            blend_factors(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ZERO);
            auto expected_cached = expected;
            expected_cached[2] = GL_DST_ALPHA;
            expected_cached[3] = GL_ZERO;
            if (!renderer.draw(pulse, camera) || glIsEnabled(GL_BLEND) || indexed_enabled(GL_BLEND, 1) ||
                read_blend(0) != expected_cached) {
                std::cerr << "A repeated scoped pulse changed live blend state despite a cache hit\n";
                return 10;
            }
        }
        if (glGetError() != GL_NO_ERROR) {
            std::cerr << "OpenGL error in scoped target marker blend state for " << shape << '\n';
            return 11;
        }
    }
    std::cout << "2 scoped target marker blend state cases passed\n";
    return renderer.stop() ? 0 : 3;
}
