#include "../shared/wgl_surface.hpp"
#include "../../src/modules/visual/fireballs_warning.hpp"
#include "../../src/modules/visual/hud_font_metrics.hpp"
#include "../../src/modules/visual/name_tags_background.hpp"
#include "../../src/render/visual/item_esp_labels_gl.hpp"
#include "../../src/render/visual/world_glyph_batch.hpp"
#include "../../src/render/world_depth_gl.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <optional>
#include <utility>

namespace {

constexpr GLenum add = 0x8006, reverse_subtract = 0x800b;
constexpr GLint extent = 32;
constexpr std::array<double, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

struct Case {
    GLenum face, winding, rgb_equation, alpha_equation;
    opendrip::PlayerTagCpuBackgroundState draw_state;
    bool host_alpha;
    float clear_depth;
    std::array<float, 2> expected_color;
    float expected_depth;
    std::optional<opendrip::PlayerBlend> published_blend = std::nullopt;
};

bool near_channel(GLubyte actual, float expected) {
    return std::abs(actual - expected * 255.f) <= 2.f;
}

bool check_immediate_glyph(opendrip::DroppedItemLabelsGl& renderer, const opendrip::FireballWarningCamera& camera) {
    struct Test {
        GLenum face, winding;
        bool cull_back, visible;
    };
    constexpr std::array cases{
        Test{GL_BACK, GL_CW, false, true},
        Test{GL_FRONT, GL_CW, false, false},
        Test{GL_FRONT, GL_CW, true, true},
        Test{GL_FRONT, GL_CCW, true, false},
    };
    auto model = identity;
    model[0] = model[5] = 0.21;
    const opendrip::PlayerTagImmediateLine line{
        {"H", {}, {}, {-3.0, -5.0}, 0xffff0000u, 0.f, false, false, false}, model,
    };
    glClearColor(0, 0, 0, 0);
    glClearDepth(0.875);
    for (const auto& test : cases) {
        glDepthMask(GL_TRUE);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDepthMask(GL_FALSE);
        glCullFace(test.face);
        glFrontFace(test.winding);
        if (!renderer.draw_immediate_player_tags({line}, camera, true, false, test.cull_back)) {
            std::cerr << "Could not submit immediate CPU glyph\n";
            return false;
        }

        std::array<GLubyte, extent * extent * 4> color{};
        std::array<GLfloat, extent * extent> depth{};
        glReadPixels(0, 0, extent, extent, GL_RGBA, GL_UNSIGNED_BYTE, color.data());
        glReadPixels(0, 0, extent, extent, GL_DEPTH_COMPONENT, GL_FLOAT, depth.data());
        bool have_ink = false, have_depth = false;
        for (std::size_t index = 0; index < depth.size(); ++index) {
            have_ink |= color[4 * index] > 16;
            have_depth |= std::abs(depth[index] - 0.5f) < 0.0001f;
        }
        GLint face = 0, winding = 0;
        GLboolean depth_write = GL_TRUE;
        glGetIntegerv(GL_CULL_FACE_MODE, &face);
        glGetIntegerv(GL_FRONT_FACE, &winding);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
        if (have_ink != test.visible || have_depth != test.visible || depth_write || glIsEnabled(GL_CULL_FACE) ||
            glIsEnabled(GL_DEPTH_TEST) || face != static_cast<GLint>(test.face) ||
            winding != static_cast<GLint>(test.winding) || glGetError() != GL_NO_ERROR) {
            std::cerr << "Unexpected immediate glyph state " << test.face << ' ' << test.winding << ' '
                      << test.cull_back << ", ink " << have_ink << ", depth " << have_depth << '\n';
            return false;
        }
    }
    std::cout << cases.size() << " immediate glyph winding, depth write, and host state cases passed\n";
    return true;
}

bool check_shared_glyphs(opendrip::DroppedItemLabelsGl& renderer) {
    struct Test {
        GLenum face, winding;
        opendrip::WorldGlyphDrawState state;
        bool visible, host_depth_write;
    };
    constexpr std::array cases{
        Test{GL_FRONT, GL_CW, {}, false, false},
        Test{GL_FRONT, GL_CW, {true, false}, true, false},
        Test{GL_FRONT, GL_CW, {true, true}, true, false},
        Test{GL_BACK, GL_CW, {false, true}, true, false},
        Test{GL_FRONT, GL_CCW, {true, true}, false, false},
        Test{GL_BACK, GL_CW, {}, true, true},
    };
    auto projection = identity;
    projection[0] = projection[5] = 4.0;
    const opendrip::FireballWarningCamera camera{{}, identity, projection, 0.5f};
    const opendrip::DroppedItemLabelPose pose{0.f, 0.f, 0.f, 0.f, 0.f, 0.f, true};
    const opendrip::PlayerTagLine line{
        "H", {}, {}, {-3.0, -5.0}, 0xffff0000u, 0.f, false, false, true,
    };
    opendrip::WorldGlyphBatch batch;
    batch.append(line, opendrip::HudTextColorCodes::section);
    batch.sort();
    glViewport(0, 0, extent, extent);
    glReadBuffer(GL_BACK);
    glClearColor(0, 0, 0, 0);
    glClearDepth(0.875);
    glDepthFunc(GL_LESS);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    for (const auto& test : cases) {
        glDepthMask(GL_TRUE);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDepthMask(test.host_depth_write ? GL_TRUE : GL_FALSE);
        glCullFace(test.face);
        glFrontFace(test.winding);
        if (!renderer.draw_world_glyphs(batch, 1, camera, pose, test.state)) {
            std::cerr << "Could not submit shared glyph\n";
            return false;
        }
        std::array<GLubyte, extent * extent * 4> color{};
        std::array<GLfloat, extent * extent> depth{};
        glReadPixels(0, 0, extent, extent, GL_RGBA, GL_UNSIGNED_BYTE, color.data());
        glReadPixels(0, 0, extent, extent, GL_DEPTH_COMPONENT, GL_FLOAT, depth.data());
        bool have_ink = false, have_depth = false;
        for (std::size_t index = 0; index < depth.size(); ++index) {
            have_ink |= color[4 * index] > 16;
            have_depth |= std::abs(depth[index] - 0.5025f) < 0.0001f;
        }
        GLint face = 0, winding = 0;
        GLboolean depth_write = GL_FALSE;
        glGetIntegerv(GL_CULL_FACE_MODE, &face);
        glGetIntegerv(GL_FRONT_FACE, &winding);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
        const bool writes = test.visible && (test.host_depth_write || test.state.depth_write);
        if (have_ink != test.visible || have_depth != writes || face != static_cast<GLint>(test.face) ||
            winding != static_cast<GLint>(test.winding) || (depth_write == GL_TRUE) != test.host_depth_write ||
            glIsEnabled(GL_CULL_FACE) || glIsEnabled(GL_DEPTH_TEST) || glIsEnabled(GL_BLEND) || glGetError()) {
            std::cerr << "Unexpected shared glyph state " << test.face << ' ' << test.winding << ' '
                      << test.state.cull_back << ' ' << test.state.depth_write
                      << ", ink " << have_ink << ", depth " << have_depth << '\n';
            return false;
        }
    }
    std::cout << cases.size() << " shared glyph winding, depth write, and host state cases passed\n";
    return true;
}

bool check_shared_glyph_eye_fallback(opendrip::DroppedItemLabelsGl& renderer) {
    using namespace opendrip;
    constexpr float eye = 0.625f;
    auto projection = identity;
    projection[0] = projection[5] = 4.0;
    const FireballWarningCamera camera{{}, identity, projection, 0.5f};
    const std::array text_anchor{-0.1, static_cast<double>(eye), 0.0};
    const std::array icon_anchor{0.145, static_cast<double>(eye), 0.0};
    WorldGlyphBatch batch;
    batch.append(PlayerTagLine{"H", text_anchor, text_anchor, {-3.0, -5.0}, 0xffff0000u, 0.f, false, false, true},
                 HudTextColorCodes::section);
    batch.append(PlayerTagEquipmentIcon{
        {icon_anchor, icon_anchor, {-5.0, -6.0}, 0.f, false, false, true}, 0xff00ff00u, 1, false, false,
    });
    batch.sort();
    glCullFace(GL_BACK);
    glFrontFace(GL_CW);
    glDepthMask(GL_TRUE);

    using Pixels = std::pair<std::array<GLubyte, extent * extent * 4>, std::array<GLfloat, extent * extent>>;
    const auto capture = [&](float previous_eye, Pixels& pixels) {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        const DroppedItemLabelPose pose{0.f, 0.f, 0.f, 0.f, eye, previous_eye, true};
        if (!renderer.draw_world_glyphs(batch, 2, camera, pose, {})) {
            return false;
        }
        glReadPixels(0, 0, extent, extent, GL_RGBA, GL_UNSIGNED_BYTE, pixels.first.data());
        glReadPixels(0, 0, extent, extent, GL_DEPTH_COMPONENT, GL_FLOAT, pixels.second.data());
        return glGetError() == GL_NO_ERROR;
    };
    Pixels full_eye{}, missing_eye{}, different_eye{};
    if (!capture(eye, full_eye) || !capture(-1.f, missing_eye) || !capture(0.5f, different_eye)) {
        std::cerr << "Could not submit world glyph eye history cases\n";
        return false;
    }
    bool visible_text = false, visible_icon = false;
    for (std::size_t index = 0; index < full_eye.second.size(); ++index) {
        visible_text |= full_eye.first[4 * index] > 16;
        visible_icon |= full_eye.first[4 * index + 1] > 16;
    }
    if (!visible_text || !visible_icon || full_eye != missing_eye || full_eye == different_eye) {
        std::cerr << "Unexpected world glyph eye history, text " << visible_text << ", icon " << visible_icon
                  << ", equal to sentinel " << (full_eye == missing_eye) << ", equal to distinct history "
                  << (full_eye == different_eye) << '\n';
        return false;
    }
    std::cout << "World text and equipment match the missing previous eye height fallback\n";
    return true;
}

bool check_scoped_immediate_blend(opendrip::DroppedItemLabelsGl& renderer,
                                  const opendrip::FireballWarningCamera& camera) {
    using namespace opendrip;
    glClearColor(0.5f, 0.5f, 0.5f, 0.25f);
    glClearDepth(0.875);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CW);
    const WorldRasterScope raster(WorldDepthState{true, GL_LESS, true}, false, false);
    constexpr std::array<GLenum, 4> properties{0x80c9, 0x80c8, 0x80cb, 0x80ca};
    const auto blend_matches = [&](bool enabled, GLint source) {
        std::array<GLint, properties.size()> actual{};
        for (std::size_t index = 0; index < properties.size(); ++index) {
            glGetIntegerv(properties[index], &actual[index]);
        }
        const auto& blend = raster.blend();
        return blend && blend->enabled == enabled && blend->source == source &&
               blend->destination == GL_ONE_MINUS_SRC_ALPHA &&
               (glIsEnabled(GL_BLEND) == GL_TRUE) == enabled &&
               actual == std::array{source, GL_ONE_MINUS_SRC_ALPHA, source, GL_ONE_MINUS_SRC_ALPHA};
    };
    const auto background_matches = [&](bool enabled, float expected_color, float expected_alpha) {
        glDepthMask(GL_TRUE);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDepthMask(GL_FALSE);
        if (!renderer.draw_player_tag_cpu_background({identity, {0.1f, 0.1f, 0.1f, 0.6f}}, camera, true, {})) {
            return false;
        }
        std::array<GLubyte, 4> rgba{};
        GLfloat depth = 0.0f;
        glReadPixels(extent / 2, extent / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        glReadPixels(extent / 2, extent / 2, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
        return near_channel(rgba[0], expected_color) && near_channel(rgba[3], expected_alpha) &&
               std::abs(depth - 0.875f) < 0.00001f && blend_matches(enabled, GL_ONE) &&
               glIsEnabled(GL_DEPTH_TEST) == GL_FALSE && glIsEnabled(GL_CULL_FACE) == GL_FALSE;
    };

    set_world_blend_function(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    set_world_blend_enabled(true);
    if (!background_matches(true, 0.3f, 0.7f)) {
        std::cerr << "CPU background did not inherit the scoped premultiplied factors\n";
        return false;
    }
    set_world_blend_enabled(false);
    if (!background_matches(false, 0.1f, 0.6f)) {
        std::cerr << "CPU background changed the scoped blend disable left by a host label\n";
        return false;
    }
    if (renderer.draw_immediate_player_tags({}, camera, true, false, false) || !blend_matches(true, GL_SRC_ALPHA) ||
        glIsEnabled(GL_CULL_FACE) != GL_FALSE) {
        std::cerr << "Empty custom text did not leave the scoped straight factors\n";
        return false;
    }
    auto model = identity;
    model[0] = model[5] = 0.21;
    const PlayerTagImmediateLine letter{{"H", {}, {}, {-3.0, -5.0}, 0xffff0000u, 0.f, false, false, false}, model};
    if (!renderer.draw_immediate_player_tags({letter}, camera, true, false, false) || !blend_matches(true, GL_ONE) ||
        glIsEnabled(GL_CULL_FACE) != GL_TRUE || glGetError() != GL_NO_ERROR) {
        std::cerr << "Custom text did not leave the scoped premultiplied factors\n";
        return false;
    }
    std::cout << "Scoped CPU backgrounds and immediate text preserve the phase blend sequence\n";
    return true;
}

int check_compatibility_surface() {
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
    using BlendEquationSeparate = void(APIENTRY*)(GLenum, GLenum);
    using BlendFuncSeparate = void(APIENTRY*)(GLenum, GLenum, GLenum, GLenum);
    const auto equations = reinterpret_cast<BlendEquationSeparate>(
        reinterpret_cast<void*>(wglGetProcAddress("glBlendEquationSeparate")));
    const auto factors = reinterpret_cast<BlendFuncSeparate>(
        reinterpret_cast<void*>(wglGetProcAddress("glBlendFuncSeparate")));
    if (!equations || !factors) {
        return 77;
    }

    constexpr auto clip_bias = opendrip::player_tag_gpu_background_clip_bias;
    constexpr float published_depth = 0.5f + clip_bias * 0.5f;
    using opendrip::PlayerBlend;
    const std::array cases{
        Case{GL_BACK,  GL_CW,  add,              add,              {},            true, 0.875f, {0.26f, 0.46f}, 0.5f},
        Case{GL_BACK,  GL_CW,  add,              add,              {true, false}, true, 0.875f, {0.30f, 0.70f}, 0.5f},
        Case{GL_BACK,  GL_CW,  reverse_subtract, add,              {},            false,0.875f, {0.14f, 0.46f}, 0.5f},
        Case{GL_BACK,  GL_CW,  add,              reverse_subtract, {},            false,0.875f, {0.26f, 0.0f},  0.5f},
        Case{GL_FRONT, GL_CW,  add,              add,              {},            false,0.875f, {0.50f, 0.25f}, 0.875f},
        Case{GL_BACK,  GL_CCW, add,              add,              {},            false,0.875f, {0.50f, 0.25f}, 0.875f},
        Case{GL_FRONT, GL_CW,  add,              add,              {false, true}, false,0.875f, {0.26f, 0.46f}, 0.5f},
        Case{GL_BACK,  GL_CW,  add,              add,              {},            false,0.25f,  {0.50f, 0.25f}, 0.25f},
        Case{GL_FRONT, GL_CCW, reverse_subtract, add,              {},            false,0.875f, {0.14f, 0.46f}, published_depth,
             PlayerBlend::source_alpha},
        Case{GL_FRONT, GL_CCW, add,              reverse_subtract, {},            false,0.875f, {0.30f, 0.0f}, published_depth,
             PlayerBlend::premultiplied},
        Case{GL_FRONT, GL_CCW, reverse_subtract, reverse_subtract, {},            false,0.875f, {0.10f, 0.60f}, published_depth,
             PlayerBlend::disabled},
    };
    const opendrip::PlayerTagBackground quad{identity, {0.1f, 0.1f, 0.1f, 0.6f}};
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    opendrip::DroppedItemLabelsGl renderer;
    glViewport(0, 0, extent, extent);
    glReadBuffer(GL_BACK);
    glDisable(GL_DITHER);
    glClearColor(0.5f, 0.5f, 0.5f, 0.25f);
    glDepthFunc(GL_LESS);

    for (std::size_t i = 0; i < cases.size(); ++i) {
        const auto& test = cases[i];
        glDepthMask(GL_TRUE);
        glClearDepth(test.clear_depth);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDepthMask(GL_FALSE);
        glDisable(GL_DEPTH_TEST);
        const bool host_blend = test.published_blend == PlayerBlend::disabled;
        host_blend ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glCullFace(test.face);
        glFrontFace(test.winding);
        glAlphaFunc(GL_NEVER, 0.625f);
        test.host_alpha ? glEnable(GL_ALPHA_TEST) : glDisable(GL_ALPHA_TEST);
        factors(GL_DST_COLOR, GL_ONE, GL_ZERO, GL_DST_ALPHA);
        equations(test.rgb_equation, test.alpha_equation);

        const bool submitted = test.published_blend
            ? renderer.draw_player_tag_backgrounds({quad}, camera, clip_bias, true, *test.published_blend)
            : renderer.draw_player_tag_cpu_background(quad, camera, true, test.draw_state);
        if (!submitted) {
            std::cerr << "Could not submit CPU background case " << i << '\n';
            return 1;
        }
        std::array<GLubyte, 4> color{};
        GLfloat depth = 0.f, reference = 0.f;
        glReadPixels(extent / 2, extent / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, color.data());
        glReadPixels(extent / 2, extent / 2, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
        constexpr std::array<GLenum, 10> properties{
            GL_CULL_FACE_MODE, GL_FRONT_FACE, 0x8009, 0x883d, 0x80c9, 0x80c8, 0x80cb, 0x80ca,
            GL_ALPHA_TEST_FUNC, GL_DEPTH_FUNC,
        };
        std::array<GLint, properties.size()> actual{};
        for (std::size_t property = 0; property < properties.size(); ++property) {
            glGetIntegerv(properties[property], &actual[property]);
        }
        const std::array<GLint, properties.size()> expected{
            static_cast<GLint>(test.face), static_cast<GLint>(test.winding), static_cast<GLint>(test.rgb_equation),
            static_cast<GLint>(test.alpha_equation), GL_DST_COLOR, GL_ONE, GL_ZERO, GL_DST_ALPHA, GL_NEVER, GL_LESS,
        };
        GLboolean depth_write = GL_TRUE;
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
        glGetFloatv(GL_ALPHA_TEST_REF, &reference);
        if (!near_channel(color[0], test.expected_color[0]) || !near_channel(color[3], test.expected_color[1]) ||
            std::abs(depth - test.expected_depth) > 0.0001f || actual != expected || depth_write ||
            glIsEnabled(GL_CULL_FACE) || glIsEnabled(GL_DEPTH_TEST) ||
            (glIsEnabled(GL_BLEND) != GL_FALSE) != host_blend ||
            (glIsEnabled(GL_ALPHA_TEST) != GL_FALSE) != test.host_alpha || reference != 0.625f ||
            glGetError() != GL_NO_ERROR) {
            std::cerr << "Unexpected CPU background case " << i << " color " << static_cast<int>(color[0]) << ' '
                      << static_cast<int>(color[3]) << ", depth " << depth << '\n';
            return 2;
        }
    }
    std::cout << cases.size() << " immediate and published CPU background color, depth, and host state cases passed\n";
    equations(add, add);
    glDisable(GL_BLEND);
    return check_immediate_glyph(renderer, camera) && check_shared_glyphs(renderer) &&
           check_shared_glyph_eye_fallback(renderer) && check_scoped_immediate_blend(renderer, camera) ? 0 : 3;
}

}

int main() {
    const int compatibility = check_compatibility_surface();
    if (compatibility != 0) {
        return compatibility;
    }
    WglSurface surface;
    if (!surface.open(extent, extent, 24, true)) {
        std::cout << "Exact OpenGL 4.2 core context unavailable for the shared glyph fallback check\n";
        return 0;
    }
    opendrip::DroppedItemLabelsGl renderer;
    return check_shared_glyphs(renderer) && check_shared_glyph_eye_fallback(renderer) ? 0 : 4;
}
