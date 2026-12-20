#include "gl_blur_work_dispatch.hpp"
#undef wglGetProcAddress
#undef glClear
#undef glDrawElements
#undef glBindTexture
#undef glTexImage2D

#include "../shared/wgl_surface.hpp"
#include "../../src/modules/movement/fake_lag.hpp"
#include "../../src/modules/visual/block_esp_mesh.hpp"
#include "../../src/modules/visual/fireballs_warning.hpp"
#include "../../src/modules/visual/hud_font_metrics.hpp"
#include "../../src/modules/visual/outlines.hpp"
#include "../../src/modules/visual/player_esp_boxes.hpp"
#include "../../src/modules/visual/player_esp_skeleton.hpp"
#include "../../src/modules/visual/radar.hpp"
#include "../../src/modules/visual/trajectories.hpp"
#include "../../src/modules/visual/tracers.hpp"
#include "../../src/render/gl_blur_work.hpp"
#include "../../src/render/rectangles.hpp"
#include "../../src/render/visual/bed_plates.hpp"
#include "../../src/render/visual/chat_panel.hpp"
#include "../../src/render/visual/hud_gl_internal.hpp"
#include "../../src/render/visual/item_esp_labels_gl.hpp"
#include "../../src/render/visual/player_esp_skeleton_gpu.hpp"
#include "../../src/render/visual/radar.hpp"
#include "../../src/render/visual/sdf_text_atlas.hpp"
#include "../../src/render/visual/trajectories_gl.hpp"
#include "../../src/render/visual/world_glyph_glint.hpp"
#include "../../src/render/world_box_gl.hpp"
#include "../../src/render/world_depth_gl.hpp"

#include <opendrip/hud_frame.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using opendrip::BlurFramebuffer;
using opendrip::GlBlurWork;

constexpr GLenum draw_framebuffer_binding = 0x8ca6;
constexpr GLenum read_framebuffer_binding = 0x8caa;
constexpr GLenum draw_framebuffer_target = 0x8ca9;
constexpr GLenum read_framebuffer_target = 0x8ca8;
constexpr GLenum framebuffer_target = 0x8d40;
constexpr GLenum rgba16f = 0x881a;
constexpr GLenum rasterizer_discard = 0x8c89;
constexpr GLenum texture0 = 0x84c0;
constexpr GLenum active_texture = 0x84e0;

struct AtlasUpload {
    GLint unit;
    GLuint texture;
    GLsizei width;
    GLint format;
};

std::vector<AtlasUpload>* atlas_uploads = nullptr;

using ClearBuffer = void (APIENTRY*)(GLenum, GLint, const GLfloat*);
ClearBuffer driver_clear_buffer = nullptr;
using UseProgram = void (APIENTRY*)(GLuint);
using UniformLocationQuery = GLint (APIENTRY*)(GLuint, const char*);
UseProgram driver_use_program = nullptr;
UniformLocationQuery driver_uniform_location = nullptr;
unsigned program_changes = 0;
GLuint last_nonzero_program = 0;
unsigned uniform_queries = 0;
unsigned active_texture_queries = 0;
using FramebufferBinder = void (APIENTRY*)(GLenum, GLuint);
FramebufferBinder driver_bind_framebuffer = nullptr;
GLuint watched_framebuffer = 0;
unsigned framebuffer_binds = 0;

void APIENTRY record_bind_framebuffer(GLenum target, GLuint name) {
    if (name == watched_framebuffer) ++framebuffer_binds;
    driver_bind_framebuffer(target, name);
}

void APIENTRY record_use_program(GLuint program) {
    ++program_changes;
    if (program) last_nonzero_program = program;
    driver_use_program(program);
}

GLint APIENTRY record_uniform_query(GLuint program, const char* name) {
    ++uniform_queries;
    return driver_uniform_location(program, name);
}

using CheckFramebuffer = GLenum (APIENTRY*)(GLenum);
CheckFramebuffer driver_check_framebuffer = nullptr;
using GetAttachment = void (APIENTRY*)(GLenum, GLenum, GLenum, GLint*);

struct AllocationFailureProbe {
    struct Candidate {
        GLint framebuffer = 0;
        GLint texture = 0;
        GLint depth = 0;
        GLenum status = 0;
    };
    const GetAttachment get_attachment;
    std::array<Candidate, 4> candidates{};
    std::size_t count = 0;
};

AllocationFailureProbe* active_allocation_failure = nullptr;

using HudRasterState = std::array<GLboolean, 4>;

struct ClearEvent {
    GLenum attachment;
    GLint framebuffer;
    GLboolean scissor;
    GLboolean discard;
    std::array<GLint, 4> box;
    std::array<GLint, 4> viewport;
    HudRasterState raster;
    GLbitfield mask;
    std::array<GLfloat, 4> color_value;
    GLdouble depth_value;
};

struct ClearTrace {
    std::array<ClearEvent, 32> events{};
    std::size_t count = 0;
};

ClearTrace* active_trace = nullptr;

struct WorldRasterModes {
    GLint winding = GL_CCW;
    std::array<GLint, 2> polygon{};

    bool operator==(const WorldRasterModes& other) const {
        return winding == other.winding && polygon == other.polygon;
    }
};

WorldRasterModes read_world_raster_modes() {
    WorldRasterModes result;
    glGetIntegerv(GL_FRONT_FACE, &result.winding);
    glGetIntegerv(GL_POLYGON_MODE, result.polygon.data());
    return result;
}

std::vector<WorldRasterModes>* active_world_raster_trace = nullptr;
using DrawBufferSelection = std::array<GLint, 4>;
std::vector<DrawBufferSelection>* active_hud_output_trace = nullptr;

HudRasterState hud_raster_state() {
    GLboolean depth_write = GL_FALSE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
    return {glIsEnabled(GL_DEPTH_TEST), glIsEnabled(GL_CULL_FACE), glIsEnabled(GL_STENCIL_TEST), depth_write};
}

constexpr std::array<GLenum, 4> blend_factor_names{0x80c9, 0x80c8, 0x80cb, 0x80ca};

struct BlendReadback {
    bool enabled;
    std::array<GLint, 4> factors;
    bool operator==(const BlendReadback& other) const {
        return enabled == other.enabled && factors == other.factors;
    }
};

BlendReadback read_live_blend() {
    BlendReadback result{glIsEnabled(GL_BLEND) == GL_TRUE, {}};
    for (std::size_t i = 0; i < blend_factor_names.size(); ++i) {
        glGetIntegerv(blend_factor_names[i], &result.factors[i]);
    }
    return result;
}

struct HudRasterDraw {
    GLint framebuffer;
    HudRasterState state;
    GLenum primitive;
    GLsizei count;
    GLfloat line_width;
    GLint cull_face;
    bool instanced;
    BlendReadback blend;
};

std::vector<HudRasterDraw>* active_hud_raster_trace = nullptr;
std::vector<HudRasterDraw>* active_hud_instanced_raster_trace = nullptr;
struct SceneBindTrace {
    GLuint name;
    unsigned attempts = 0;
    GLboolean blend_enabled = GL_FALSE;
};
SceneBindTrace* active_scene_bind = nullptr;
using DrawElementsInstanced = void (APIENTRY*)(GLenum, GLsizei, GLenum, const void*, GLsizei);
DrawElementsInstanced driver_draw_elements_instanced = nullptr;

DrawBufferSelection hud_draw_buffers() {
    constexpr GLenum draw_buffer0 = 0x8825;
    DrawBufferSelection buffers{};
    for (std::size_t index = 0; index < buffers.size(); ++index) {
        glGetIntegerv(draw_buffer0 + static_cast<GLenum>(index), &buffers[index]);
    }
    return buffers;
}

using DispatchCompute = void (APIENTRY*)(GLuint, GLuint, GLuint);
DispatchCompute driver_dispatch_compute = nullptr;
std::vector<std::array<float, 3>>* active_player_eye_trace = nullptr;

struct DepthState {
    GLboolean test = GL_FALSE;
    GLint function = GL_LESS;
    GLboolean write = GL_FALSE;
    GLdouble clear_value = 1.0;

    bool operator==(const DepthState& other) const {
        return test == other.test && function == other.function && write == other.write &&
               clear_value == other.clear_value;
    }
};

struct DepthClearTrace {
    std::size_t count = 0;
    DepthState state;
    GLboolean cull = GL_FALSE;
};

DepthClearTrace* active_depth_trace = nullptr;

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

DepthState read_depth_state() {
    DepthState state;
    state.test = glIsEnabled(GL_DEPTH_TEST);
    glGetIntegerv(GL_DEPTH_FUNC, &state.function);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &state.write);
    glGetDoublev(GL_DEPTH_CLEAR_VALUE, &state.clear_value);
    return state;
}

void verify_world_depth_clear() {
    constexpr std::array flags{false, true};
    const DepthState initial = read_depth_state();
    const auto initial_cull = glIsEnabled(GL_CULL_FACE);
    const opendrip::WorldDepthRestore restore;
    glDepthFunc(GL_GREATER);
    glDepthMask(GL_FALSE);
    glClearDepth(0.375);
    for (const bool enabled : flags) {
        if (enabled) {
            glEnable(GL_DEPTH_TEST);
        } else {
            glDisable(GL_DEPTH_TEST);
        }
        const DepthState incoming = read_depth_state();
        for (const bool completed : flags) {
            (enabled ? glEnable : glDisable)(GL_CULL_FACE);
            DepthClearTrace trace;
            {
                const opendrip::WorldDepthRestore world_depth;
                active_depth_trace = &trace;
                if (completed) {
                    opendrip::prepare_world_depth_clear();
                }
                blur_work_fixture::clear(GL_DEPTH_BUFFER_BIT);
                active_depth_trace = nullptr;
                require(read_depth_state().clear_value == incoming.clear_value,
                        "world clear changed the incoming depth clear value");
            }
            require(trace.count == 1, "world phase did not issue exactly one direct depth clear");
            const DepthState expected = completed ? DepthState{GL_TRUE, GL_LEQUAL, GL_TRUE, incoming.clear_value}
                                                  : incoming;
            require(trace.state == expected, "unexpected depth state at the direct world clear");
            require(trace.cull == (completed || enabled ? GL_TRUE : GL_FALSE),
                    "unexpected face culling state at the direct world clear");
            require(read_depth_state() == incoming, "world phase did not restore the incoming depth state");
        }
    }
    (initial_cull ? glEnable : glDisable)(GL_CULL_FACE);
    glClearDepth(initial.clear_value);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the world depth clear trace");
}

void verify_world_raster_cache() {
    using opendrip::WorldDepthState;
    using opendrip::WorldRasterScope;
    const opendrip::WorldDepthRestore restore_depth;
    const opendrip::WorldCullRestore restore_cull;
    const auto clear_value = read_depth_state().clear_value;
    const DepthState incoming{GL_FALSE, GL_GREATER, GL_FALSE, clear_value};
    const DepthState live_terminal{GL_TRUE, GL_LEQUAL, GL_TRUE, clear_value};
    constexpr WorldDepthState cached_terminal{true, GL_LEQUAL, true};
    const auto seed_live = [] {
        glDisable(GL_DEPTH_TEST);
        glDepthFunc(GL_GREATER);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
    };
    const auto expect_cached_depth = [](const WorldRasterScope& scope, WorldDepthState expected) {
        const auto& actual = scope.depth();
        require(actual && actual->test == expected.test && actual->function == expected.function &&
                    actual->write == expected.write,
                "world depth cache reported incorrect publication values");
    };
    const auto trace_terminal = [] {
        DepthClearTrace trace;
        opendrip::prepare_world_depth_clear();
        active_depth_trace = &trace;
        blur_work_fixture::clear(GL_DEPTH_BUFFER_BIT);
        active_depth_trace = nullptr;
        return trace;
    };

    struct Case {
        std::optional<WorldDepthState> depth;
        std::optional<bool> cull;
        DepthState expected_depth;
        GLboolean expected_cull;
    };
    const std::array cases{
        Case{cached_terminal, true, incoming, GL_FALSE},
        Case{WorldDepthState{false, GL_LEQUAL, true}, true, {GL_TRUE, GL_GREATER, GL_FALSE, clear_value}, GL_FALSE},
        Case{WorldDepthState{true, GL_NEVER, true}, true, {GL_FALSE, GL_LEQUAL, GL_FALSE, clear_value}, GL_FALSE},
        Case{WorldDepthState{true, GL_LEQUAL, false}, true, {GL_FALSE, GL_GREATER, GL_TRUE, clear_value}, GL_FALSE},
        Case{cached_terminal, false, incoming, GL_TRUE},
        Case{cached_terminal, std::nullopt, incoming, GL_TRUE},
        Case{std::nullopt, true, live_terminal, GL_FALSE},
        Case{std::nullopt, std::nullopt, live_terminal, GL_TRUE},
    };
    for (const auto& test : cases) {
        seed_live();
        WorldRasterScope scope(test.depth, test.cull);
        const auto trace = trace_terminal();
        require(trace.count == 1 && trace.state == test.expected_depth && trace.cull == test.expected_cull,
                "terminal clear did not respect the independent world raster caches");
        if (test.depth) {
            expect_cached_depth(scope, cached_terminal);
        } else {
            require(!scope.depth(), "live fallback produced a publishable world depth cache");
        }
    }

    seed_live();
    constexpr WorldDepthState cached_incoming{false, GL_NEVER, false};
    {
        WorldRasterScope scope(cached_incoming, false);
        {
            const opendrip::WorldDepthRestore rollback_depth;
            const opendrip::WorldCullRestore rollback_cull;
            opendrip::prepare_world_depth_clear();
            expect_cached_depth(scope, cached_terminal);
        }
        expect_cached_depth(scope, cached_incoming);
        require(read_depth_state() == incoming && glIsEnabled(GL_CULL_FACE) == GL_FALSE,
                "world raster rollback did not restore the original driver state");
        const auto result = trace_terminal();
        require(result.state == live_terminal && result.cull == GL_TRUE,
                "world raster rollback did not restore the logical state used by the next transition");
    }
    require(!WorldRasterScope::current(), "world raster cache escaped its scope");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the world raster cache trace");
}

void verify_reach_history_depth() {
    constexpr std::array flags{false, true};
    constexpr std::array<int, 2> physical{64, 64};
    constexpr std::array<float, 2> logical{64.0f, 64.0f};
    constexpr opendrip::FireballWarningMatrix identity{
        1.0, 0.0, 0.0, 0.0,
        0.0, 1.0, 0.0, 0.0,
        0.0, 0.0, 1.0, 0.0,
        0.0, 0.0, 0.0, 1.0,
    };
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    auto rejected = camera;
    rejected.has_projection = false;
    auto box = identity;
    box[0] = box[5] = box[10] = 0.25;

    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    const opendrip::WorldDepthRestore restore;
    glDepthFunc(GL_GREATER);
    glDepthMask(GL_FALSE);
    for (const bool enabled : flags) {
        if (enabled) {
            glEnable(GL_DEPTH_TEST);
        } else {
            glDisable(GL_DEPTH_TEST);
        }
        const DepthState incoming = read_depth_state();
        for (const bool outline : flags) {
            opendrip::PositionTrailLayout trail{{0.25f, 0.5f, 0.75f, 1.0f}, {}, outline};
            require(!world.draw_reach_history(trail, rejected, physical, logical),
                    "Reach History admitted a view without projection");
            require(read_depth_state() == incoming, "a rejected Reach History view changed depth state");
            for (const bool populated : flags) {
                if (populated) {
                    trail.boxes.push_back(box);
                }
                {
                    const opendrip::WorldDepthRestore phase;
                    require(world.draw_reach_history(trail, camera, physical, logical),
                            "Reach History rejected a valid draw");
                    require(glIsEnabled(GL_DEPTH_TEST) == (outline ? GL_FALSE : GL_TRUE),
                            outline ? "outlined Reach History left depth testing enabled"
                                    : "direct Reach History left depth testing disabled");
                }
                require(read_depth_state() == incoming, "the world phase did not restore depth after Reach History");
            }
        }
    }
    const auto original_smooth = glIsEnabled(GL_LINE_SMOOTH);
    const opendrip::PositionTrailLayout empty{{0.25f, 0.5f, 0.75f, 1.0f}, {}, false};
    for (const bool legacy : flags) {
        glDisable(GL_LINE_SMOOTH);
        {
            opendrip::WorldRasterScope raster{std::nullopt, std::nullopt};
            if (legacy) {
                raster.track_legacy_line_smooth();
            }
            require(!world.draw_reach_history(empty, rejected, physical, logical) && !glIsEnabled(GL_LINE_SMOOTH),
                    "a rejected Reach History view changed line smoothing");
            require(world.draw_reach_history(empty, camera, physical, logical) &&
                        glIsEnabled(GL_LINE_SMOOTH) == static_cast<GLboolean>(legacy),
                    "an empty Reach History draw did not hand off the version-specific line state");
            glDisable(GL_LINE_SMOOTH);
            require(world.draw_reach_history(empty, camera, physical, logical) && !glIsEnabled(GL_LINE_SMOOTH),
                    "Reach History repeated a line-smoothing request already in the logical cache");
            opendrip::set_world_line_smooth(false);
            require(world.draw_reach_history(empty, camera, physical, logical), "could not replay Reach History");
        }
        require(glIsEnabled(GL_LINE_SMOOTH) == static_cast<GLboolean>(legacy),
                "world scope exit changed the line state inherited from Reach History");
    }
    glDisable(GL_LINE_SMOOTH);
    require(world.draw_reach_history(empty, camera, physical, logical) && !glIsEnabled(GL_LINE_SMOOTH),
            "standalone Reach History did not restore line smoothing");
    (original_smooth ? glEnable : glDisable)(GL_LINE_SMOOTH);
    require(world.stop() && work.stop(), "could not release Reach History test resources");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in Reach History draws");
}

void verify_world_layer_depth() {
    constexpr std::array flags{false, true};
    constexpr std::array<int, 2> physical{64, 64};
    constexpr std::array<float, 2> logical{64.0f, 64.0f};
    constexpr opendrip::FireballWarningMatrix identity{
        1.0, 0.0, 0.0, 0.0,
        0.0, 1.0, 0.0, 0.0,
        0.0, 0.0, 1.0, 0.0,
        0.0, 0.0, 0.0, 1.0,
    };
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    auto rejected = camera;
    rejected.has_projection = false;
    auto trail_box = identity;
    trail_box[0] = trail_box[5] = trail_box[10] = 0.25;
    constexpr std::array<float, 4> color{0.25f, 0.5f, 0.75f, 1.0f};
    const opendrip::BlockHighlightInstance block{{}, color, {0.25f, 0.25f, 0.25f}, 0.0f};
    opendrip::DroppedItemRecord visible{};
    visible.bounds_min = {-0.125, -0.125, -0.125};
    visible.bounds_max = {0.125, 0.125, 0.125};
    visible.rgb = {color[0], color[1], color[2]};
    auto culled = visible;
    culled.bounds_min[0] += 16.0;
    culled.bounds_max[0] += 16.0;
    const std::array<std::vector<opendrip::DroppedItemRecord>, 3> drops{{{visible}, {culled}, {}}};
    const std::array styles{opendrip::dropped_item_box_style(1, 0), opendrip::dropped_item_box_style(1, 1),
                            opendrip::dropped_item_box_style(0, 1)};
    const opendrip::DroppedItemBoxView drop_view{{}, 0.0f, 0.0f};

    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    const opendrip::WorldDepthRestore restore;
    std::uint64_t revision = 0;
    const auto draw = [&](const DepthState& expected, bool deferred, const char* message, const auto& submit) {
        const auto incoming = read_depth_state();
        {
            const opendrip::WorldDepthRestore phase;
            world.begin_frame(physical);
            require(submit() && read_depth_state() == expected, message);
            require(world.present(1.0f, physical) == deferred, "unexpected deferred world presentation");
            if (deferred) {
                require(read_depth_state() == expected, "deferred world presentation changed the depth handoff");
            }
        }
        require(read_depth_state() == incoming, "the world phase did not restore incoming layer depth state");
    };

    for (const auto function : {GL_GREATER, GL_NEVER}) {
        glDepthFunc(function);
        for (const bool test : flags) {
            (test ? glEnable : glDisable)(GL_DEPTH_TEST);
            for (const bool write : flags) {
                glDepthMask(write ? GL_TRUE : GL_FALSE);
                const auto incoming = read_depth_state();
                auto outline = incoming;
                outline.test = GL_FALSE;
                outline.write = GL_TRUE;

                for (const bool deferred : flags) {
                    const opendrip::BlockHighlightDrawSettings settings{54, 0, 1, deferred ? 0 : 1, 0.75f};
                    for (const bool populated : flags) {
                        opendrip::BlockHighlightMesh mesh;
                        if (populated) {
                            mesh.ordinary.push_back(block);
                        }
                        draw(outline, deferred, deferred ? "deferred Block ESP depth handoff differed"
                                                        : "immediate Block ESP depth handoff differed", [&] {
                            std::optional<opendrip::PolygonOffsetRestore> offset;
                            return world.draw_block_highlights(mesh, ++revision, camera, settings,
                                                               physical, logical, offset);
                        });
                    }
                }

                for (const auto& style : styles) {
                    for (const auto& records : drops) {
                        auto expected = incoming;
                        if (!records.empty()) {
                            expected = outline;
                            if (style.composite_count == 0) {
                                expected.write = incoming.write;
                            }
                        }
                        draw(expected, !records.empty() && style.composite_count == 2,
                             "Item ESP depth handoff differed", [&] {
                            return world.draw_dropped_items(records, camera, drop_view, style, physical, logical);
                        });
                    }
                }

                for (const bool outlined : flags) {
                    opendrip::PositionTrailLayout trail{color, {}, outlined};
                    draw(incoming, false, "a rejected Position Trail view changed depth state", [&] {
                        return !world.draw_position_trail(trail, rejected, physical, logical);
                    });
                    for (const bool populated : flags) {
                        if (populated) {
                            trail.boxes.push_back(trail_box);
                        }
                        draw(outline, false, outlined ? "outlined Position Trail depth handoff differed"
                                                      : "direct Position Trail depth handoff differed", [&] {
                            return world.draw_position_trail(trail, camera, physical, logical);
                        });
                    }
                }
            }
        }
    }
    require(world.stop() && work.stop(), "could not release world layer test resources");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the world layer depth test");
}

void verify_shared_source_depth_on_resize() {
    constexpr std::array<int, 2> original_size{64, 64};
    constexpr std::array<int, 2> resized{65, 64};
    constexpr std::array<float, 2> logical_size{64.0f, 64.0f};
    constexpr opendrip::FireballWarningMatrix identity{
        1.0, 0.0, 0.0, 0.0,
        0.0, 1.0, 0.0, 0.0,
        0.0, 0.0, 1.0, 0.0,
        0.0, 0.0, 0.0, 1.0,
    };
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    const opendrip::PositionTrailLayout empty_reach{{0.0f, 1.0f, 0.0f, 0.5f}, {}, false};
    const opendrip::BlockHighlightDrawSettings settings{54, 0, 0, 1, 1.0f};
    opendrip::BlockHighlightMesh mesh;
    mesh.ordinary.push_back({{}, {0.0f, 1.0f, 0.0f, 1.0f}, {0.25f, 0.25f, 0.25f}, 0.0f});
    constexpr std::array<GLubyte, 3> black{};
    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    const opendrip::WorldDepthRestore restore;
    glViewport(0, 0, original_size[0], original_size[1]);
    glReadBuffer(GL_BACK);
    glDrawBuffer(GL_BACK);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_SCISSOR_TEST);
    glDisable(rasterizer_discard);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glDepthFunc(GL_LESS);

    const auto block = [&](double clip_z, GLboolean write) {
        auto view = camera;
        view.projection[14] = clip_z;
        glDepthMask(write);
        glClear(GL_COLOR_BUFFER_BIT);
        {
            const opendrip::WorldDepthRestore phase;
            world.begin_frame(original_size);
            std::optional<opendrip::PolygonOffsetRestore> offset;
            // Only the projection changes from one frame to the next.
            require(world.draw_block_highlights(mesh, 1, view, settings, original_size, logical_size, offset),
                    "shared depth test could not draw Block ESP");
        }
        std::array<GLubyte, 4> pixel{};
        glReadPixels(original_size[0] / 2, original_size[1] / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
        return std::array{pixel[0], pixel[1], pixel[2]};
    };
    const auto reach = [&](const std::array<int, 2>& size) {
        glDepthMask(GL_FALSE);
        const opendrip::WorldDepthRestore phase;
        world.begin_frame(size);
        require(world.draw_reach_history(empty_reach, camera, size, {}),
                "shared depth test could not draw Reach History");
    };
    const auto prime_near_depth = [&] {
        // Separate the cubes along Z so all far fragments fail against the primed depth.
        require(block(-0.5, GL_TRUE)[1] > 0, "near Block ESP did not establish the source depth");
        require(block(0.5, GL_FALSE) == black, "far Block ESP passed the retained near depth");
    };

    prime_near_depth();
    reach(original_size);
    require(block(0.5, GL_FALSE) == black, "same-size Reach History discarded the existing source depth");
    reach(resized);
    reach(original_size);
    const auto after_reach = block(0.5, GL_FALSE);
    require(after_reach[1] > 0, "Reach History resize left stale Block ESP source depth");
    require(after_reach == block(0.5, GL_TRUE), "Reach History resize differed from a writable far-depth clear");

    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(opendrip_hud_gl_create(),
                                                                      opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create a HUD renderer for the shared depth test");
    const OpenDripHudGlFrameV1 hud_frame{sizeof(hud_frame), 0, 1, 0, nullptr, nullptr, nullptr, nullptr};
    const auto draw_hud = [&](const std::array<int, 2>& size) {
        glDepthMask(GL_TRUE);
        require(opendrip::hud_gl_draw_window_frame(*hud, hud_frame, work, size[0], size[1], nullptr, false) ==
                    OPENDRIP_OK,
                "shared depth test could not draw the HUD frame");
    };
    prime_near_depth();
    draw_hud(original_size);
    require(block(0.5, GL_FALSE) == black, "same-size HUD drawing discarded the existing source depth");
    draw_hud(resized);
    draw_hud(original_size);
    require(block(0.5, GL_FALSE) == after_reach, "HUD-only resize left stale Block ESP source depth");
    require(world.stop() && work.stop(), "could not release shared depth test resources");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the shared depth resize test");
}

GLint framebuffer() {
    GLint result = 0;
    glGetIntegerv(draw_framebuffer_binding, &result);
    return result;
}

void record_hud_raster_draw(std::vector<HudRasterDraw>* trace, GLenum primitive, GLsizei count, bool instanced = false) {
    if (trace) {
        GLfloat line_width = 1.0f;
        GLint cull_face = GL_BACK;
        glGetFloatv(GL_LINE_WIDTH, &line_width);
        glGetIntegerv(GL_CULL_FACE_MODE, &cull_face);
        trace->push_back({framebuffer(), hud_raster_state(), primitive, count, line_width, cull_face, instanced,
                          read_live_blend()});
    }
}

void APIENTRY record_instanced_raster_draw(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instances) {
    record_hud_raster_draw(active_hud_instanced_raster_trace, mode, count, true);
    driver_draw_elements_instanced(mode, count, type, indices, instances);
}

GLenum APIENTRY fail_fourth_framebuffer(GLenum target) {
    constexpr GLenum color_attachment = 0x8ce0, depth_attachment = 0x8d00, object_name = 0x8cd1;
    constexpr GLenum incomplete_attachment = 0x8cd6;
    const auto status = driver_check_framebuffer(target);
    if (active_allocation_failure) {
        auto& probe = *active_allocation_failure;
        const auto index = probe.count++;
        if (index < probe.candidates.size()) {
            auto& candidate = probe.candidates[index];
            candidate.framebuffer = framebuffer();
            candidate.status = status;
            probe.get_attachment(target, color_attachment, object_name, &candidate.texture);
            probe.get_attachment(target, depth_attachment, object_name, &candidate.depth);
            if (index + 1 == probe.candidates.size()) {
                return incomplete_attachment;
            }
        }
    }
    return status;
}

std::array<GLint, 4> rectangle(GLenum state) {
    std::array<GLint, 4> result{};
    glGetIntegerv(state, result.data());
    return result;
}

opendrip::DroppedItemRecord centered_drop(const std::array<float, 3>& rgb) {
    opendrip::DroppedItemRecord drop;
    // Center the box after the drop's zero-phase vertical offset.
    drop.bounds_min = {-0.125, -0.35, -0.125};
    drop.bounds_max = {0.125, -0.10, 0.125};
    drop.rgb = rgb;
    return drop;
}

void verify_dropped_item_near_plane() {
    constexpr std::array<int, 2> physical{64, 64};
    constexpr std::array<float, 2> logical{64.0f, 64.0f};
    constexpr double near_plane = 0.05, far_plane = 1000.0;
    constexpr double depth_span = far_plane - near_plane;
    constexpr opendrip::FireballWarningMatrix projection{
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, -(far_plane + near_plane) / depth_span, -1,
        0, 0, -2 * far_plane * near_plane / depth_span, 0,
    };
    opendrip::FireballWarningCamera camera{{}, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0.1953125, 1},
                                           projection, 0.0f};
    const opendrip::DroppedItemBoxView view{{0.0, static_cast<double>(0.1f) + 0.125, 0.0}, 0.0f, 0.0f};
    constexpr double half_depth = static_cast<double>(0.490625f) / 3.0;
    opendrip::DroppedItemRecord drop;
    drop.bounds_min = {-0.02, -0.02, -half_depth};
    drop.bounds_max = {0.02, 0.02, half_depth};
    drop.rgb = {0.0f, 1.0f, 0.0f};
    const std::vector records{drop};
    const auto style = opendrip::dropped_item_box_style(1, 0);

    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    glViewport(0, 0, physical[0], physical[1]);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_SCISSOR_TEST);
    glDisable(rasterizer_discard);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);

    const auto draw = [&] {
        glClear(GL_COLOR_BUFFER_BIT);
        {
            const opendrip::WorldRenderScope frame(work, physical);
            const opendrip::WorldDepthRestore depth;
            world.begin_frame(physical);
            std::vector<WorldRasterModes> trace;
            active_world_raster_trace = &trace;
            const bool drawn = world.draw_dropped_items(records, camera, view, style, physical, logical);
            active_world_raster_trace = nullptr;
            require(drawn && trace.size() == 1, "the dropped-item near-plane probe did not reach the cube shader");
        }
        std::array<GLubyte, 4> pixel{};
        glReadPixels(physical[0] / 2, physical[1] / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
        return pixel[1];
    };

    // The farthest face rounds just outside the clip plane when the model-view is applied first.
    require(draw() == 0, "dropped-item cube rasterized past the near clip plane");
    camera.model_view[14] -= 1.0 / 4096.0;
    require(draw() > 0, "dropped-item cube was still clipped after moving inside the near plane");
    require(world.stop() && work.stop(), "could not release dropped-item near-plane probe resources");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the dropped-item near-plane probe");
}

void verify_block_highlight_world_translation() {
    constexpr std::array<int, 2> physical{64, 64};
    constexpr std::array<float, 2> logical{64.0f, 64.0f};
    constexpr opendrip::FireballWarningMatrix identity{
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
    };
    auto projection = identity;
    projection[0] = 0.5;
    projection[5] = 0.75;
    opendrip::FireballWarningCamera camera{{}, identity, projection, 0.0f};
    const opendrip::BlockHighlightDrawSettings settings{54, 0, 0, 1, 1.0f};
    opendrip::BlockHighlightMesh mesh;
    mesh.ordinary.push_back({{}, {0.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 0.75f, 0.5f}, 0.0f});

    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    glViewport(0, 0, physical[0], physical[1]);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_SCISSOR_TEST);
    glDisable(rasterizer_discard);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);

    std::uint64_t revision = 0;
    const auto draw = [&](float x, float z) {
        camera.position = {x, 0.0, z};
        mesh.ordinary.front().center = {x, 0.0f, z};
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        {
            const opendrip::WorldRenderScope frame(work, physical);
            const opendrip::WorldDepthRestore depth;
            std::optional<opendrip::PolygonOffsetRestore> offset;
            world.begin_frame(physical);
            require(world.draw_block_highlights(mesh, ++revision, camera, settings, physical, logical, offset),
                    "could not draw the translated block highlight");
        }
        std::array<GLubyte, physical[0] * physical[1] * 4> pixels{};
        glReadPixels(0, 0, physical[0], physical[1], GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        return pixels;
    };

    const auto baseline = draw(0.0f, 0.0f);
    require(baseline[(32 * physical[0] + 32) * 4 + 1] > 0, "reference block highlight was empty");
    constexpr float world_offset = 16777218.0f;
    require(draw(world_offset, -world_offset) == baseline && draw(-world_offset, world_offset) == baseline,
            "block vertices lost local extent before camera translation");
    require(world.stop() && work.stop(), "could not release translated block highlight resources");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the translated block highlight probe");
}

void verify_block_bloom() {
    constexpr std::array<int, 2> physical{64, 64};
    constexpr std::array<float, 2> logical{64.f, 64.f};
    constexpr opendrip::FireballWarningMatrix identity{
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
    };
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.f};
    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    glViewport(0, 0, physical[0], physical[1]);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_SCISSOR_TEST);
    glDisable(rasterizer_discard);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glClearColor(0.f, 0.f, 0.f, 0.f);

    std::uint64_t revision = 0;
    const auto draw = [&](int version, int style, int mode, float bloom) {
        // A unit cube at the origin projects to [16,48) on both axes.
        opendrip::BlockHighlightMesh mesh;
        mesh.ordinary.push_back({{}, {0.f, mode == 0 ? 0.5f : 1.f / 1.5f, 0.f, 1.f}, {1.f, 1.f, 1.f}, 0.f});
        const opendrip::BlockHighlightDrawSettings settings{version, 0, style, mode, 1.f};
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        {
            const opendrip::WorldRenderScope frame(work, physical, 0u);
            const opendrip::WorldDepthRestore depth;
            std::optional<opendrip::PolygonOffsetRestore> offset;
            world.begin_frame(physical);
            require(world.draw_block_highlights(mesh, ++revision, camera, settings, physical, logical, offset),
                    "block bloom source draw failed");
            require(world.present(bloom, physical) == (mode == 0), "unexpected block bloom submission");
            require(!world.present(bloom, physical), "a block bloom pass was submitted twice");
        }
        std::array<GLubyte, 64> green{};
        glReadPixels(0, 32, 64, 1, GL_GREEN, GL_UNSIGNED_BYTE, green.data());
        require(green[16] > 0 && green[47] > 0, "block outline was empty");
        require((green[32] != 0) == (style == 0), "block fill and outline modes diverged");
        return green;
    };
    for (int version : {15, 54}) {
        for (int style : {0, 1}) {
            const auto fast = draw(version, style, 1, 1.f);
            const auto zero = draw(version, style, 0, 0.f);
            const auto half = draw(version, style, 0, 0.5f);
            const auto full = draw(version, style, 0, 1.f);
            for (int x : {13, 50}) {
                require(fast[x] == 0 && zero[x] == 0, "disabled bloom leaked outside the block");
                require(half[x] > 0 && full[x] > half[x], "block halo did not follow bloom strength");
            }
            require(draw(version, style, 1, 1.f) == fast && draw(version, style, 0, 0.5f) == half,
                    "switching graphics left a stale block halo");
        }
    }
    require(world.stop() && work.stop(), "could not release block bloom resources");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the block bloom probe");
}

void verify_world_viewport_handoff() {
    constexpr std::array<int, 2> physical{64, 64};
    constexpr std::array<int, 2> resized{60, 64};
    constexpr std::array<GLint, 4> incoming{4, 6, 24, 24};
    constexpr std::array<GLint, 4> empty_viewport{4, 6, 0, 0};
    constexpr std::array<GLint, 4> full{0, 0, physical[0], physical[1]};
    constexpr std::array<float, 2> logical{64.0f, 64.0f};
    constexpr GLint sub_x = incoming[0] + incoming[2] / 2, sub_y = incoming[1] + incoming[3] / 2;
    constexpr opendrip::FireballWarningMatrix identity{
        1.0, 0.0, 0.0, 0.0,
        0.0, 1.0, 0.0, 0.0,
        0.0, 0.0, 1.0, 0.0,
        0.0, 0.0, 0.0, 1.0,
    };
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    const opendrip::DroppedItemBoxView view{{}, 0.0f, 0.0f};
    const auto direct = opendrip::dropped_item_box_style(1, 0);
    const auto outline = opendrip::dropped_item_box_style(1, 1);
    const auto deferred_outline = opendrip::dropped_item_box_style(0, 1);
    const std::vector red{centered_drop({1.0f, 0.0f, 0.0f})};
    const std::vector green{centered_drop({0.0f, 1.0f, 0.0f})};

    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_SCISSOR_TEST);
    glDisable(rasterizer_discard);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);

    const auto start = [](const std::array<GLint, 4>& host_viewport) {
        glViewport(host_viewport[0], host_viewport[1], host_viewport[2], host_viewport[3]);
        glClear(GL_COLOR_BUFFER_BIT);
    };
    const auto pixel = [](GLint x, GLint y) {
        std::array<GLubyte, 4> result{};
        glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, result.data());
        return result;
    };
    const auto verify_host = [](const std::array<GLint, 4>& host_viewport) {
        GLint read = -1;
        glGetIntegerv(read_framebuffer_binding, &read);
        require(rectangle(GL_VIEWPORT) == host_viewport && framebuffer() == 0 && read == 0,
                "the world phase did not restore the host viewport and framebuffer bindings");
    };
    const auto draw_direct = [&](const std::array<int, 2>& size, const std::array<GLint, 4>& host_viewport,
                                 bool rebuilt) {
        start(host_viewport);
        const std::array<GLint, 4> physical_viewport{0, 0, size[0], size[1]};
        {
            const opendrip::WorldRenderScope viewport(work, size);
            const opendrip::WorldDepthRestore depth;
            world.begin_frame(size);
            require(world.draw_dropped_items(red, camera, view, direct, size, logical),
                    "the direct drop viewport witness failed to draw");
            require(rectangle(GL_VIEWPORT) == (rebuilt ? physical_viewport : host_viewport),
                    "a direct drop used the wrong viewport after target access");
        }
        verify_host(host_viewport);
        const bool subviewport_drawn = !rebuilt && host_viewport[2] > 0 && host_viewport[3] > 0;
        require((pixel(size[0] / 2, size[1] / 2)[0] > 0) == rebuilt &&
                    (pixel(sub_x, sub_y)[0] > 0) == subviewport_drawn,
                "a direct drop rasterized in the wrong viewport");
    };
    const auto draw_after_outline = [&](const opendrip::DroppedItemBoxStyle& style, bool deferred) {
        start(incoming);
        const auto& following_viewport = deferred ? full : incoming;
        {
            const opendrip::WorldRenderScope viewport(work, physical);
            const opendrip::WorldDepthRestore depth;
            world.begin_frame(physical);
            require(world.draw_dropped_items(green, camera, view, style, physical, logical) &&
                        rectangle(GL_VIEWPORT) == incoming,
                    "a warm outline with a full cached viewport changed the live subviewport");
            using BindFramebuffer = void (APIENTRY*)(GLenum, GLuint);
            const auto bind = reinterpret_cast<BindFramebuffer>(reinterpret_cast<void*>(wglGetProcAddress("glBindFramebuffer")));
            bind(read_framebuffer_target, work.shared_target(opendrip::SharedTarget::world_source).framebuffer);
            const bool source_drawn_in_subviewport = pixel(sub_x, sub_y)[1] > 0 &&
                                                    pixel(physical[0] / 2, physical[1] / 2)[1] == 0;
            bind(read_framebuffer_target, 0);
            require(source_drawn_in_subviewport, "the warm outline did not draw its source in the subviewport");
            require(world.present(1.0f, physical) == deferred && rectangle(GL_VIEWPORT) == following_viewport,
                    "shared world blur did not leave the expected viewport");
            require(world.draw_dropped_items(red, camera, view, direct, physical, logical) &&
                        rectangle(GL_VIEWPORT) == following_viewport,
                    "the following world draw changed the live viewport");
        }
        verify_host(incoming);
        require((pixel(physical[0] / 2, physical[1] / 2)[0] > 0) == deferred &&
                    (pixel(sub_x, sub_y)[0] > 0) == !deferred,
                "the following world draw rasterized outside its inherited viewport");
    };

    draw_direct(physical, incoming, true);
    draw_direct(physical, incoming, false);
    draw_after_outline(outline, false);
    draw_direct(resized, incoming, true);
    require(world.stop() && work.stop(), "could not reset the world viewport test targets");
    draw_direct(physical, empty_viewport, true);
    draw_direct(physical, empty_viewport, false);
    draw_after_outline(deferred_outline, true);
    require(world.stop() && work.stop(), "could not release the world viewport test resources");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the world viewport test");
}

template<class Function>
Function fragment_probe_proc(const char* name) {
    const auto result = wglGetProcAddress(name);
    const auto value = reinterpret_cast<std::intptr_t>(result);
    return value >= -1 && value <= 3 ? nullptr : reinterpret_cast<Function>(reinterpret_cast<void*>(result));
}

class IndexedBlendRestore {
public:
    IndexedBlendRestore() {
        if (!blend_func_) {
            blend_func_ = fragment_probe_proc<BlendFunc>("glBlendFuncSeparateiARB");
        }
        require(blend_func_ && enable_ && disable_ && is_enabled_ && get_integer_, "could not load indexed blend probes");
        GLint draw_buffers = 0;
        glGetIntegerv(0x8824, &draw_buffers); // GL_MAX_DRAW_BUFFERS
        for (GLuint buffer = 0; buffer < static_cast<GLuint>(draw_buffers); ++buffer) {
            original_.push_back(read(buffer));
        }
    }

    ~IndexedBlendRestore() {
        for (GLuint buffer = 0; buffer < original_.size(); ++buffer) {
            const auto& state = original_[buffer];
            const auto& factors = state.factors;
            blend_func_(buffer, factors[0], factors[1], factors[2], factors[3]);
            (state.enabled ? enable_ : disable_)(GL_BLEND, buffer);
        }
    }

    IndexedBlendRestore(const IndexedBlendRestore&) = delete;
    IndexedBlendRestore& operator=(const IndexedBlendRestore&) = delete;

    std::size_t count() const { return original_.size(); }

    BlendReadback read(GLuint buffer) const {
        BlendReadback result{is_enabled_(GL_BLEND, buffer) == GL_TRUE, {}};
        for (std::size_t i = 0; i < blend_factor_names.size(); ++i) {
            get_integer_(blend_factor_names[i], buffer, &result.factors[i]);
        }
        return result;
    }

private:
    using BlendFunc = void (APIENTRY*)(GLuint, GLenum, GLenum, GLenum, GLenum);
    using IndexedEnable = void (APIENTRY*)(GLenum, GLuint);
    using IndexedEnabled = GLboolean (APIENTRY*)(GLenum, GLuint);
    using IndexedInteger = void (APIENTRY*)(GLenum, GLuint, GLint*);
    BlendFunc blend_func_ = fragment_probe_proc<BlendFunc>("glBlendFuncSeparatei");
    const IndexedEnable enable_ = fragment_probe_proc<IndexedEnable>("glEnablei");
    const IndexedEnable disable_ = fragment_probe_proc<IndexedEnable>("glDisablei");
    const IndexedEnabled is_enabled_ = fragment_probe_proc<IndexedEnabled>("glIsEnabledi");
    const IndexedInteger get_integer_ = fragment_probe_proc<IndexedInteger>("glGetIntegeri_v");
    std::vector<BlendReadback> original_;
};

struct ArrowMeshTrace {
    GLint vao = 0;
    unsigned draws = 0;
};

ArrowMeshTrace* active_arrow_mesh = nullptr;

void record_arrow_mesh(GLenum mode, GLsizei count, GLenum type, const GLvoid* indices) {
    if (!active_arrow_mesh || mode != GL_TRIANGLES) {
        return;
    }
    require(count == 3 && type == GL_UNSIGNED_SHORT && indices == nullptr, "HUD arrow did not submit its indexed triangle");
    GLint vao = 0;
    glGetIntegerv(0x85b5, &vao); // GL_VERTEX_ARRAY_BINDING
    require(vao != 0, "HUD arrow VAO was missing");
    if (active_arrow_mesh->vao == 0) {
        using GetBuffer = void (APIENTRY*)(GLenum, std::ptrdiff_t, std::ptrdiff_t, void*);
        const auto buffer = fragment_probe_proc<GetBuffer>("glGetBufferSubData");
        require(buffer != nullptr, "missing HUD arrow index readback entry point");
        std::array<GLushort, 3> elements{};
        buffer(0x8893, 0, sizeof(elements), elements.data()); // GL_ELEMENT_ARRAY_BUFFER
        require(elements == std::array<GLushort, 3>{0, 2, 1}, "HUD arrow used the wrong index winding");
        active_arrow_mesh->vao = vao;
    }
    require(vao == active_arrow_mesh->vao, "HUD arrows did not reuse their VAO");
    ++active_arrow_mesh->draws;
}

struct WorldStripTrace {
    GLint vao = 0;
    std::vector<int> reverse_y;
    std::vector<GLboolean> blend;
};

WorldStripTrace* active_world_strip_trace = nullptr;

void record_world_strip(GLenum mode, GLsizei count, GLenum type, const GLvoid* indices) {
    if (!active_world_strip_trace || mode != GL_TRIANGLE_STRIP) {
        return;
    }
    require(count == 4 && type == GL_UNSIGNED_SHORT && indices == nullptr,
            "a world composite did not submit four unsigned-short strip indices");
    constexpr GLenum current_program = 0x8b8d;
    constexpr GLenum vertex_array_binding = 0x85b5;
    constexpr GLenum element_array_buffer = 0x8893;
    using GetLocation = GLint (APIENTRY*)(GLuint, const char*);
    using GetUniform = void (APIENTRY*)(GLuint, GLint, GLint*);
    using GetBuffer = void (APIENTRY*)(GLenum, std::ptrdiff_t, std::ptrdiff_t, void*);
    const auto location = fragment_probe_proc<GetLocation>("glGetUniformLocation");
    const auto uniform = fragment_probe_proc<GetUniform>("glGetUniformiv");
    const auto buffer = fragment_probe_proc<GetBuffer>("glGetBufferSubData");
    GLint vao = 0;
    GLint program = 0;
    glGetIntegerv(vertex_array_binding, &vao);
    glGetIntegerv(current_program, &program);
    const auto y_location = location(program, "reverse_strip_y");
    require(vao != 0 && y_location >= 0, "a world composite did not bind the strip mesh and program");
    auto& trace = *active_world_strip_trace;
    if (trace.vao == 0) {
        trace.vao = vao;
        std::array<GLushort, 4> elements{};
        buffer(element_array_buffer, 0, sizeof(elements), elements.data());
        require(elements == std::array<GLushort, 4>{0, 1, 3, 2}, "unexpected world strip indices");
    }
    require(vao == trace.vao, "the world composite did not reuse its strip mesh");
    GLint reverse_y = 0;
    uniform(program, y_location, &reverse_y);
    trace.reverse_y.push_back(reverse_y);
    trace.blend.push_back(glIsEnabled(GL_BLEND));
}

void verify_world_strips() {
    constexpr std::array<int, 2> physical{64, 64};
    constexpr std::array<float, 2> logical{64.0f, 64.0f};
    constexpr opendrip::FireballWarningMatrix identity{
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
    };
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    const std::vector drops{centered_drop({0.0f, 1.0f, 0.0f})};
    const std::vector players{opendrip::PlayerSkeletonRecord{}};
    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    const opendrip::WorldDepthRestore depth;
    WorldStripTrace trace;
    const auto verify = [&](const auto& submit, const std::vector<int>& expected) {
        world.begin_frame(physical);
        trace.reverse_y.clear();
        trace.blend.clear();
        active_world_strip_trace = &trace;
        const bool drew = submit();
        active_world_strip_trace = nullptr;
        require(drew && trace.reverse_y == expected, "unexpected world strip submission order or orientation");
    };
    verify([&] {
        return world.draw_dropped_items(drops, camera, {}, opendrip::dropped_item_box_style(1, 1),
                                        physical, logical);
    }, {1});
    verify([&] {
        return world.draw_dropped_items(drops, camera, {}, opendrip::dropped_item_box_style(0, 1),
                                        physical, logical) && world.present(1.0f, physical);
    }, {1, 1, 0, 0, 0, 0, 0});
    verify([&] {
        return world.draw_player_skeletons(players, camera, {}, true, physical, logical,
                                            opendrip::PlayerBoxPass::none);
    }, {1});
    for (const bool extended : {false, true}) {
        verify([&] {
            return world.draw_player_models(players, camera, {}, {1.0f, 4.0f, extended}, physical, logical,
                                            opendrip::PlayerBoxPass::none);
        }, extended ? std::vector<int>{1, 1, 1, 0, 0, 0, 0, 0} : std::vector<int>{1, 1, 1});
    }
    require(world.stop() && work.stop(), "could not release world strip test resources");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in world strip draws");
}

void verify_world_fragment_state() {
    using Bind = void (APIENTRY*)(GLenum, GLuint);
    using Generate = void (APIENTRY*)(GLsizei, GLuint*);
    using Delete = void (APIENTRY*)(GLsizei, const GLuint*);
    using Attach = void (APIENTRY*)(GLenum, GLenum, GLenum, GLuint);
    using Storage = void (APIENTRY*)(GLenum, GLenum, GLsizei, GLsizei);
    using Samples = void (APIENTRY*)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
    using Blit = void (APIENTRY*)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
    using Check = GLenum (APIENTRY*)(GLenum);
    const auto bind = fragment_probe_proc<Bind>("glBindFramebuffer");
    const auto bind_renderbuffer = fragment_probe_proc<Bind>("glBindRenderbuffer");
    const auto generate = fragment_probe_proc<Generate>("glGenFramebuffers");
    const auto generate_renderbuffers = fragment_probe_proc<Generate>("glGenRenderbuffers");
    const auto remove = fragment_probe_proc<Delete>("glDeleteFramebuffers");
    const auto remove_renderbuffers = fragment_probe_proc<Delete>("glDeleteRenderbuffers");
    const auto attach = fragment_probe_proc<Attach>("glFramebufferRenderbuffer");
    const auto storage = fragment_probe_proc<Storage>("glRenderbufferStorage");
    const auto sample_storage = fragment_probe_proc<Samples>("glRenderbufferStorageMultisample");
    const auto blit = fragment_probe_proc<Blit>("glBlitFramebuffer");
    const auto check = fragment_probe_proc<Check>("glCheckFramebufferStatus");
    require(bind && bind_renderbuffer && generate && generate_renderbuffers && remove && remove_renderbuffers &&
                attach && storage && check, "could not load the world fragment probe framebuffer APIs");

    constexpr GLenum renderbuffer = 0x8d41;
    constexpr GLenum color_attachment = 0x8ce0;
    constexpr GLenum multisample = 0x809d;
    constexpr GLenum alpha_coverage = 0x809e;
    constexpr GLenum alpha_one = 0x809f;
    constexpr std::array<GLenum, 4> flags{GL_COLOR_LOGIC_OP, multisample, alpha_coverage, alpha_one};
    constexpr int extent = 64;
    constexpr std::array<int, 2> physical{extent, extent};
    constexpr std::array<float, 2> logical{extent, extent};
    constexpr opendrip::FireballWarningMatrix identity{
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
    };
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    const opendrip::DroppedItemBoxView view{{}, 0.0f, 0.0f};
    const std::vector green{centered_drop({0.0f, 1.0f, 0.0f})};
    auto style = opendrip::dropped_item_box_style(1, 0);

    const auto flag_state = [&] {
        std::array<GLboolean, flags.size()> enabled{};
        for (std::size_t index = 0; index < flags.size(); ++index) enabled[index] = glIsEnabled(flags[index]);
        return enabled;
    };
    const auto query = [](GLenum state) {
        GLint value = 0;
        glGetIntegerv(state, &value);
        return value;
    };
    const auto original_flags = flag_state();
    const auto original_logic = query(GL_LOGIC_OP_MODE);
    const auto original_renderbuffer = query(0x8ca7);
    const auto original_draw = framebuffer();
    const auto original_read = query(read_framebuffer_binding);
    const auto original_viewport = rectangle(GL_VIEWPORT);
    std::array<GLuint, 2> targets{}, colors{};
    generate(static_cast<GLsizei>(targets.size()), targets.data());
    generate_renderbuffers(static_cast<GLsizei>(colors.size()), colors.data());
    const auto allocate = [&](std::size_t index, GLsizei samples) {
        require(targets[index] && colors[index], "could not generate world fragment probe objects");
        bind(framebuffer_target, targets[index]);
        bind_renderbuffer(renderbuffer, colors[index]);
        if (samples) {
            sample_storage(renderbuffer, samples, GL_RGBA8, extent, extent);
        } else {
            storage(renderbuffer, GL_RGBA8, extent, extent);
        }
        attach(framebuffer_target, color_attachment, renderbuffer, colors[index]);
        glDrawBuffer(color_attachment);
        glReadBuffer(color_attachment);
        require(check(framebuffer_target) == 0x8cd5, "world fragment probe framebuffer is incomplete");
    };

    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    const auto render = [&](GLuint target) {
        bind(framebuffer_target, target);
        glViewport(0, 0, extent, extent);
        constexpr GLfloat black[4]{};
        driver_clear_buffer(GL_COLOR, 0, black);
        const auto incoming_flags = flag_state();
        const auto incoming_mode = query(GL_LOGIC_OP_MODE);
        const auto incoming_depth = read_depth_state();
        {
            const opendrip::WorldRenderScope frame(work, physical);
            const opendrip::WorldDepthRestore depth;
            world.begin_frame(physical);
            require(world.draw_dropped_items(green, camera, view, style, physical, logical),
                    "world fragment probe draw failed");
        }
        require(flag_state() == incoming_flags && query(GL_LOGIC_OP_MODE) == incoming_mode &&
                    read_depth_state() == incoming_depth && framebuffer() == static_cast<GLint>(target) &&
                    query(read_framebuffer_binding) == static_cast<GLint>(target) &&
                    rectangle(GL_VIEWPORT) == std::array<GLint, 4>{0, 0, extent, extent},
                "world fragment probe changed host GL state");
    };
    const auto green_pixel = [] {
        std::array<GLubyte, 4> pixel{};
        glReadPixels(extent / 2, extent / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
        return pixel[1];
    };
    glDisable(alpha_coverage);
    glDisable(alpha_one);
    glEnable(GL_COLOR_LOGIC_OP);
    allocate(0, 0);
    for (const GLenum logic : {GL_CLEAR, GL_COPY}) {
        glLogicOp(logic);
        render(targets[0]);
        require((green_pixel() > 0) == (logic == GL_COPY), "direct world geometry ignored the host logic operation");
    }

    const auto max_samples = query(0x8d57);
    if (sample_storage && blit && max_samples >= 2) {
        glDisable(GL_COLOR_LOGIC_OP);
        glEnable(multisample);
        allocate(1, max_samples >= 4 ? 4 : 2);
        require(query(0x80a9) >= 2, "world fragment probe did not allocate a multisample target");
        style.alpha = 0.0f;
        for (const auto& [coverage, one] : {std::array{false, false}, std::array{false, true}, std::array{true, true}}) {
            (coverage ? glEnable : glDisable)(alpha_coverage);
            (one ? glEnable : glDisable)(alpha_one);
            render(targets[1]);
            bind(draw_framebuffer_target, targets[0]);
            blit(0, 0, extent, extent, 0, 0, extent, extent, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            bind(read_framebuffer_target, targets[0]);
            require((green_pixel() > 0) == (!coverage && one),
                    "direct world geometry ignored host multisample alpha state");
        }
    } else {
        std::cout << "Multisampled world alpha checks require at least two samples\n";
    }

    require(world.stop() && work.stop(), "could not release world fragment probe resources");
    bind(draw_framebuffer_target, static_cast<GLuint>(original_draw));
    bind(read_framebuffer_target, static_cast<GLuint>(original_read));
    bind_renderbuffer(renderbuffer, static_cast<GLuint>(original_renderbuffer));
    glViewport(original_viewport[0], original_viewport[1], original_viewport[2], original_viewport[3]);
    glLogicOp(static_cast<GLenum>(original_logic));
    for (std::size_t index = 0; index < flags.size(); ++index) {
        (original_flags[index] ? glEnable : glDisable)(flags[index]);
    }
    remove(static_cast<GLsizei>(targets.size()), targets.data());
    remove_renderbuffers(static_cast<GLsizei>(colors.size()), colors.data());
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the world fragment probe");
}

void verify_world_raster_modes() {
    constexpr std::array<int, 2> physical{64, 64};
    constexpr std::array<float, 2> logical{64.0f, 64.0f};
    constexpr opendrip::FireballWarningMatrix identity{
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
    };
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    const std::vector drops{centered_drop({0.0f, 1.0f, 0.0f})};
    const std::vector players{opendrip::PlayerSkeletonRecord{}};
    const opendrip::PlayerBoxSettings boxes;
    const opendrip::PlayerSkeletonSettings skeletons;
    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    const auto original = read_world_raster_modes();

    for (const auto winding : {GL_CW, GL_CCW}) {
        for (const auto mode : {GL_LINE, GL_FILL}) {
            glFrontFace(winding);
            glPolygonMode(GL_FRONT_AND_BACK, mode);
            const WorldRasterModes incoming{winding, {mode, mode}};
            const opendrip::WorldRenderScope frame(work, physical);
            const opendrip::WorldDepthRestore depth;
            world.begin_frame(physical);

            const auto verify = [&](auto draw, std::size_t count, const char* message) {
                std::vector<WorldRasterModes> trace;
                active_world_raster_trace = &trace;
                const bool drawn = draw();
                active_world_raster_trace = nullptr;
                require(drawn && trace == std::vector(count, incoming) && read_world_raster_modes() == incoming,
                        message);
            };
            verify([&] {
                return world.draw_dropped_items(drops, camera, {}, opendrip::dropped_item_box_style(1, 0),
                                                physical, logical);
            }, 1, "dropped item submission changed the host raster modes");
            verify([&] {
                return world.draw_player_boxes(players, camera, boxes, opendrip::player_box_style(boxes),
                                               physical, logical);
            }, 1, "player box submission changed the host raster modes");
            verify([&] {
                return world.draw_player_skeletons(players, camera, skeletons, false, physical, logical,
                                                    opendrip::PlayerBoxPass::direct);
            }, 7, "player skeleton submission changed the host raster modes");
        }
    }
    glFrontFace(original.winding);
    if (original.polygon[0] == original.polygon[1]) {
        glPolygonMode(GL_FRONT_AND_BACK, original.polygon[0]);
    } else {
        glPolygonMode(GL_FRONT, original.polygon[0]);
        glPolygonMode(GL_BACK, original.polygon[1]);
    }
    require(world.stop() && work.stop(), "could not release world raster probe resources");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the world raster probe");
}

void verify_trajectory_raster_handoff() {
    using opendrip::TrajectoryGl;
    using opendrip::TrajectoryPath;
    using opendrip::TrajectoryRenderSettings;
    using opendrip::WorldDepthState;
    using opendrip::WorldRasterScope;
    constexpr int extent = 64;
    constexpr std::array<int, 2> physical{extent, extent};
    constexpr std::array<float, 2> viewport{extent, extent};
    constexpr opendrip::FireballWarningMatrix identity{
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
    };
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    const TrajectoryPath empty{};
    const TrajectoryPath single{{}, {{{0.25, 0.0, 0.0}, 1.0}}, std::nullopt};
    const TrajectoryPath discarded{{}, {{{}, 1.0}, {{0.25, 0.0, 0.0}, -1.0}}, std::nullopt};
    auto blocked = single;
    opendrip::TrajectoryHit hit{};
    hit.block = opendrip::TrajectoryBlockHit{{}, {0.0, 0.0, 1.0}};
    blocked.hit = hit;

    GlBlurWork work;
    opendrip::TrajectoryGl renderer;
    const opendrip::WorldDepthRestore restore_depth;
    const opendrip::WorldCullRestore restore_cull;
    const auto original_clear_depth = read_depth_state().clear_value;
    GLfloat original_width = 1.0f;
    std::array<GLfloat, 2> line_width_range{};
    glGetFloatv(GL_LINE_WIDTH, &original_width);
    glGetFloatv(0x846e, line_width_range.data()); // GL_ALIASED_LINE_WIDTH_RANGE
    const auto host_width = line_width_range[1] >= 2.0f ? 2.0f : 1.0f;
    const IndexedBlendRestore restore_blend;
    constexpr std::array<GLint, 4> world_factors{
        GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
    };
    const auto expect_blend = [&](const WorldRasterScope& raster, bool enabled, const auto& factors,
                                  const char* message, GLint source = GL_SRC_ALPHA) {
        const auto& blend = raster.blend();
        require(blend && blend->enabled && blend->source == source &&
                    blend->destination == GL_ONE_MINUS_SRC_ALPHA, message);
        for (GLuint buffer = 0; buffer < restore_blend.count(); ++buffer) {
            require(restore_blend.read(buffer) == BlendReadback{enabled, factors}, message);
        }
    };
    const auto expect_state = [&](const WorldRasterScope& raster, bool test, bool write, bool cull,
                                  const char* message) {
        const auto live = read_depth_state();
        const auto& cached = raster.depth();
        require(cached && cached->test == test && cached->write == write && cached->function == GL_GREATER &&
                    live.test == test && live.write == write && live.function == GL_GREATER &&
                    glIsEnabled(GL_CULL_FACE) == cull, message);
    };
    const auto draw = [&](const TrajectoryPath& path, const TrajectoryRenderSettings& settings,
                          bool held_cache_nonempty = false, bool legacy = false) {
        require(renderer.draw(path, camera, settings, viewport, legacy, 1000, held_cache_nonempty),
                "trajectory raster probe draw failed");
    };

    require(work.access_shared_targets(physical) == opendrip::SharedTargetAccess::rebuilt,
            "could not allocate trajectory raster probe target");
    {
        opendrip::WorldRenderScope frame(work, physical, static_cast<GLuint>(framebuffer()));
        frame.set_framebuffer(work.shared_target(opendrip::SharedTarget::world_source).framebuffer);
        glViewport(0, 0, extent, extent);
        glDepthFunc(GL_GREATER);
        {
            glDisable(GL_BLEND);
            glBlendFunc(GL_DST_COLOR, GL_ONE);
            const WorldRasterScope raster(std::nullopt, std::nullopt, true);
            TrajectoryGl::begin_world_draw();
            draw(empty, TrajectoryRenderSettings{});
            expect_blend(raster, false, world_factors, "empty trajectory did not hand off a deduplicated blend state");

            glBlendFunc(GL_ONE, GL_ZERO);
            TrajectoryGl::begin_world_draw();
            expect_blend(raster, false, std::array{GL_ONE, GL_ZERO, GL_ONE, GL_ZERO},
                         "a matching cached trajectory pair rewrote live blend factors");
        }
        for (const bool native : {false, true}) {
            glEnable(GL_DEPTH_TEST);
            glEnable(GL_CULL_FACE);
            glDepthMask(GL_FALSE);
            glDisable(GL_BLEND);
            const WorldRasterScope raster(WorldDepthState{true, GL_GREATER, false}, true, false);
            TrajectoryGl::begin_world_draw();
            TrajectoryRenderSettings flight;
            flight.world_projectile = true;
            flight.use_gl_line = native;
            flight.show_block = flight.show_entity = false;
            draw(discarded, flight);
            expect_state(raster, true, false, true, "discarded flight changed the world raster state");
            draw(single, flight);
            expect_state(raster, false, false, false, "single flight did not leave depth and culling disabled");

            TrajectoryRenderSettings held;
            held.use_gl_line = native;
            draw(empty, held);
            expect_state(raster, false, false, false, "empty held cache changed the world raster state");
            glLineWidth(host_width);
            draw(empty, held, true);
            expect_state(raster, true, false, false, "filtered held path did not restore only depth testing");
            GLfloat width = 0.0f;
            glGetFloatv(GL_LINE_WIDTH, &width);
            require(width == host_width, "modern trajectory changed the world line width");
            draw(empty, held, true, true);
            glGetFloatv(GL_LINE_WIDTH, &width);
            require(width == (native ? 1.0f : host_width), "legacy trajectory handed off the wrong world line width");
            draw(single, held);
            expect_state(raster, true, false, true, "solid held style without a hit did not enable culling");
            held.solid_marker = false;
            draw(single, held);
            expect_state(raster, true, false, false, "ring held style without a hit changed the write mask");
            expect_blend(raster, true, world_factors, "trajectory line draws changed the world blend handoff");
        }

        const auto clear_buffer = fragment_probe_proc<ClearBuffer>("glClearBufferfv");
        require(clear_buffer != nullptr, "could not load trajectory probe framebuffer clearing");
        constexpr std::array<GLfloat, 4> black{};
        glClearDepth(0.0);
        TrajectoryRenderSettings ring;
        ring.solid_marker = false;
        ring.show_line = false;
        for (const bool write : {false, true}) {
            clear_buffer(GL_COLOR, 0, black.data());
            glDepthMask(GL_TRUE);
            glClear(GL_DEPTH_BUFFER_BIT);
            glDepthMask(write ? GL_TRUE : GL_FALSE);
            glEnable(GL_CULL_FACE);
            glDisable(GL_DEPTH_TEST);
            const WorldRasterScope raster(WorldDepthState{false, GL_GREATER, write}, true, true);
            TrajectoryGl::begin_world_draw();
            draw(blocked, ring);
            expect_state(raster, true, true, false, "ring draw did not enable depth writes after its submission");
            expect_blend(raster, true, world_factors, "trajectory ring changed the world blend handoff");

            std::array<GLubyte, extent * extent> red{};
            glReadPixels(0, 0, extent, extent, GL_RED, GL_UNSIGNED_BYTE, red.data());
            require(std::any_of(red.begin(), red.end(), [](GLubyte value) { return value > 0; }),
                    "trajectory ring probe produced no fragments");
            std::array<GLfloat, extent * extent> depth{};
            glReadPixels(0, 0, extent, extent, GL_DEPTH_COMPONENT, GL_FLOAT, depth.data());
            require(std::all_of(depth.begin(), depth.end(), [](GLfloat value) { return value == 0.0f; }),
                    "trajectory ring wrote depth during submission");
        }

        constexpr std::array<GLint, 4> premultiplied{GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA};
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_DST_COLOR);
        const WorldRasterScope raster(std::nullopt, std::nullopt, false);
        opendrip::WorldBoxGl boxes(work);
        boxes.begin_frame(physical);
        const std::vector drops{centered_drop({0.0f, 1.0f, 0.0f})};
        require(boxes.draw_dropped_items(drops, camera, {}, opendrip::dropped_item_box_style(0, 1), physical, viewport),
                "could not populate the deferred blend probe");
        expect_blend(raster, true, premultiplied, "the deferred source did not hand off its blend", GL_ONE);
        WorldStripTrace filter;
        active_world_strip_trace = &filter;
        const bool presented = boxes.present(1.0f, physical);
        active_world_strip_trace = nullptr;
        require(presented && filter.blend == std::vector<GLboolean>{GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE},
                "deferred filter did not disable blending before its final composite");
        expect_blend(raster, true, premultiplied, "the deferred composite restored the incoming blend", GL_ONE);

        opendrip::set_world_blend_enabled(false);
        opendrip::set_world_blend_function(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        const opendrip::DroppedItemLabelPose pose{0, 0, 0, 0, 0, 0, true};
        opendrip::DroppedItemLabelsGl labels;
        opendrip::WorldGlyphBatch batch;
        require(labels.draw_world_glyphs(batch, 1, camera, pose, {false, false, true}) &&
                    !raster.blend()->enabled && raster.blend()->source == GL_SRC_ALPHA &&
                    !glIsEnabled(GL_CULL_FACE) &&
                    restore_blend.read(0) == BlendReadback{false, world_factors},
                "empty world glyphs changed blend state");
        batch.append(opendrip::PlayerTagEquipmentIcon{{{}, {}, {}, 0, false, false, true},
                                                       0xffffffffu, 0x05, false, false});
        require(labels.draw_world_glyphs(batch, 2, camera, pose, {false, false, true}), "could not draw world glyphs");
        expect_blend(raster, true, premultiplied, "published world glyphs restored the incoming blend", GL_ONE);
        require(glIsEnabled(GL_CULL_FACE) == GL_TRUE, "published world glyphs did not hand off culling");
        opendrip::prepare_world_depth_clear();
        expect_blend(raster, true, world_factors, "terminal world clear did not reset the blend factors");
        require(labels.stop() && boxes.stop(), "could not release the deferred and glyph blend probes");
    }
    glClearDepth(original_clear_depth);
    glLineWidth(original_width);
    require(renderer.stop() && work.stop(), "could not release trajectory raster probe resources");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the trajectory raster probe");
}

void verify_player_model_raster_handoff(bool gpu_available) {
    using opendrip::SharedTarget;
    constexpr std::array<int, 2> physical{64, 64};
    constexpr std::array<float, 2> logical{64.0f, 64.0f};
    constexpr opendrip::FireballWarningMatrix identity{
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
    };
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    const std::vector players{opendrip::PlayerSkeletonRecord{}};
    const opendrip::PlayerSkeletonSettings skeleton;
    const opendrip::PlayerModelSettings model;
    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    require(work.access_shared_targets(physical) == opendrip::SharedTargetAccess::rebuilt,
            "could not warm the player model targets");
    const auto target = [&](SharedTarget slot) { return static_cast<GLint>(work.shared_target(slot).framebuffer); };
    const auto main = framebuffer();
    const auto source = target(SharedTarget::world_source);
    const auto sharp = target(SharedTarget::model_outline);
    const auto copy = target(SharedTarget::model_copy);
    const auto soft = target(SharedTarget::model_effect);
    const auto filter = target(SharedTarget::blur_work);
    const auto original = hud_raster_state();
    const IndexedBlendRestore restore_blend;
    constexpr std::array<GLint, 4> straight{GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA};
    constexpr std::array<GLint, 4> premultiplied{GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA};
    constexpr std::array<GLint, 4> inherited{GL_DST_ALPHA, GL_ONE, GL_DST_ALPHA, GL_ONE};
    GLint original_cull_face = GL_BACK;
    glGetIntegerv(GL_CULL_FACE_MODE, &original_cull_face);
    const opendrip::WorldDepthRestore restore_depth;
    glCullFace(GL_FRONT_AND_BACK);
    glEnable(GL_STENCIL_TEST);
    glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_GREATER);

    const auto verify = [&](bool gpu, GLboolean cull, bool outlined, bool extended, bool tracked) {
        (cull ? glEnable : glDisable)(GL_CULL_FACE);
        glDepthMask(GL_FALSE);
        opendrip::WorldRenderScope frame(work, physical, static_cast<GLuint>(main));
        const opendrip::WorldDepthRestore depth;
        std::optional<opendrip::WorldRasterScope> raster;
        if (tracked) {
            glEnable(GL_BLEND);
            glBlendFunc(inherited[0], inherited[1]);
            raster.emplace(std::nullopt, std::nullopt, true);
        }
        world.begin_frame(physical);
        if (gpu) {
            world.prepare_players(camera, 54, nullptr, outlined ? &skeleton : nullptr, true, nullptr);
        }

        ClearTrace clears;
        std::vector<HudRasterDraw> draws;
        active_trace = &clears;
        active_hud_raster_trace = &draws;
        active_hud_instanced_raster_trace = &draws;
        const bool skeleton_drawn = !outlined || world.draw_player_skeletons(
            players, camera, skeleton, true, physical, logical, opendrip::PlayerBoxPass::none);
        const bool model_drawn = world.draw_player_models(
            players, camera, model, {1.0f, 4.0f, extended}, physical, logical, opendrip::PlayerBoxPass::none);
        active_hud_instanced_raster_trace = nullptr;
        active_hud_raster_trace = nullptr;
        active_trace = nullptr;
        require(skeleton_drawn && model_drawn, "could not draw the player model raster probe");

        const HudRasterState incoming{GL_FALSE, cull, GL_TRUE, GL_FALSE};
        const HudRasterState geometry{GL_FALSE, cull, GL_TRUE, static_cast<GLboolean>(outlined)};
        const HudRasterState contour_clear{GL_TRUE, cull, GL_TRUE, geometry[3]};
        const HudRasterState copy_clear{GL_FALSE, cull, GL_TRUE, GL_TRUE};
        const HudRasterState filtered{GL_FALSE, GL_FALSE, GL_TRUE, GL_FALSE};
        require(clears.count == 4U + 2U * outlined + 2U * extended, "unexpected player model clear count");
        std::size_t clear_index = 0;
        const auto expect_clear = [&](GLint framebuffer, GLbitfield mask, const HudRasterState& raster) {
            const auto verify_attachment = [&](GLenum attachment) {
                const auto& event = clears.events[clear_index++];
                require(event.framebuffer == framebuffer && event.mask == mask && event.attachment == attachment &&
                        event.raster == raster, "player model target clear changed the raster state or attachment");
            };
            verify_attachment(GL_COLOR);
            if (mask & GL_DEPTH_BUFFER_BIT) {
                verify_attachment(GL_DEPTH);
            }
        };
        constexpr GLbitfield color_depth = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT;
        if (outlined) {
            expect_clear(source, color_depth, incoming);
        }
        expect_clear(source, color_depth, geometry);
        expect_clear(sharp, GL_COLOR_BUFFER_BIT, contour_clear);
        expect_clear(copy, GL_COLOR_BUFFER_BIT, copy_clear);
        if (extended) {
            expect_clear(soft, color_depth, copy_clear);
        }

        require(draws.size() == 9U + 8U * outlined + 5U * extended, "unexpected player model draw count");
        std::size_t draw_index = 0;
        const auto expect_draw = [&](GLint framebuffer, GLenum primitive, GLsizei count, const HudRasterState& expected_raster,
                                     BlendReadback blend) {
            const auto& event = draws[draw_index++];
            require(event.framebuffer == framebuffer && event.primitive == primitive && event.count == count &&
                    event.state == expected_raster && event.cull_face == GL_FRONT_AND_BACK &&
                    event.instanced == (gpu && primitive == GL_TRIANGLES), "unexpected player model raster draw");
            require(!tracked || event.blend == blend, "unexpected player model blend at submission");
        };
        if (outlined) {
            for (int part = 0; part < 7; ++part) {
                expect_draw(source, GL_TRIANGLES, 36, incoming, {true, straight});
            }
            expect_draw(main, GL_TRIANGLE_STRIP, 4, incoming, {true, premultiplied});
        }
        const BlendReadback model_blend{!gpu, outlined ? premultiplied : inherited};
        for (int part = 0; part < 6; ++part) {
            expect_draw(source, GL_TRIANGLES, 36, geometry, model_blend);
        }
        expect_draw(sharp, GL_TRIANGLE_STRIP, 4, incoming, model_blend);
        expect_draw(copy, GL_TRIANGLE_STRIP, 4, incoming, model_blend);
        if (extended) {
            expect_draw(soft, GL_TRIANGLE_STRIP, 4, incoming, model_blend);
            for (int pass = 0; pass < 4; ++pass) {
                expect_draw(filter, GL_TRIANGLE_STRIP, 4, filtered, {false, premultiplied});
            }
        }
        expect_draw(main, GL_TRIANGLE_STRIP, 4, extended ? filtered : incoming, {true, premultiplied});
        const HudRasterState handoff{GL_FALSE, static_cast<GLboolean>(!extended && cull), GL_TRUE, GL_TRUE};
        require(hud_raster_state() == handoff, "unexpected raster state after the player model handoff");
        if (raster) {
            const auto& blend = raster->blend();
            require(blend && blend->enabled && blend->source == GL_ONE && blend->destination == GL_ONE_MINUS_SRC_ALPHA &&
                    read_live_blend() == BlendReadback{true, premultiplied}, "model did not preserve premultiplied blending");
        }
    };

    for (const bool gpu : {false, true}) {
        if (gpu) {
            if (!gpu_available) {
                break;
            }
            world.prepare_player_mesh();
            world.initialize_player_gpu_input();
            world.publish_players(players, skeleton, {}, model, 1.625f, -1.0f, nullptr);
            require(world.published_player_count() == 1, "could not publish the raster probe player");
        }
        for (const GLboolean cull : std::array<GLboolean, 2>{GL_FALSE, GL_TRUE}) {
            for (const bool outlined : {false, true}) {
                for (const bool extended : {false, true}) {
                    verify(gpu, cull, outlined, extended, false);
                    verify(gpu, cull, outlined, extended, true);
                }
            }
        }
    }
    glCullFace(static_cast<GLenum>(original_cull_face));
    (original[1] ? glEnable : glDisable)(GL_CULL_FACE);
    (original[2] ? glEnable : glDisable)(GL_STENCIL_TEST);
    require(world.stop() && work.stop(), "could not release player model raster probe resources");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the player model raster probe");
}

void verify_world_path_blend() {
    constexpr std::array<int, 2> physical{64, 64};
    constexpr std::array<float, 2> logical{64.f, 64.f};
    constexpr opendrip::FireballWarningMatrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    constexpr opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    constexpr std::array<GLint, 4> straight{GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA};
    constexpr std::array<GLint, 4> premultiplied{GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA};
    const IndexedBlendRestore restore_blend;
    const opendrip::WorldDepthRestore restore_depth;
    const opendrip::WorldCullRestore restore_cull;
    constexpr GLenum active_texture = 0x84e0;
    constexpr GLenum texture0 = 0x84c0;
    using ActiveTexture = void (APIENTRY*)(GLenum);
    const auto select_texture = fragment_probe_proc<ActiveTexture>("glActiveTexture");
    require(select_texture != nullptr, "could not load the world texture selector");
    GLint original_unit = texture0;
    glGetIntegerv(active_texture, &original_unit);
    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    for (const bool reach : {false, true}) {
        for (const bool outline : {false, true}) {
            for (const bool box : {false, true}) {
                const opendrip::PositionTrailLayout path{{1.f, 0.f, 0.f, 0.5f},
                    box ? std::vector{identity} : std::vector<opendrip::FireballWarningMatrix>{}, outline};
                glDisable(GL_BLEND);
                glBlendFunc(GL_DST_ALPHA, GL_ONE);
                const opendrip::WorldRenderScope frame(work, physical);
                opendrip::WorldRasterScope raster(std::nullopt, std::nullopt, false);
                raster.begin_textures({}, false);
                std::vector<HudRasterDraw> draws;
                active_hud_raster_trace = &draws;
                const bool drawn = reach ? world.draw_reach_history(path, camera, physical, logical)
                                         : world.draw_position_trail(path, camera, physical, logical);
                active_hud_raster_trace = nullptr;
                require(drawn && draws.size() == static_cast<std::size_t>(box + outline), "unexpected path draw count");
                if (box) {
                    require(draws.front().primitive == GL_TRIANGLES &&
                            draws.front().blend == BlendReadback{reach || !outline, straight},
                            "unexpected blend at world path geometry");
                }
                if (outline) {
                    require(draws.back().primitive == GL_TRIANGLE_STRIP &&
                            draws.back().blend == BlendReadback{true, premultiplied},
                            "unexpected blend at world path composite");
                    GLint binding = 0;
                    glGetIntegerv(GL_TEXTURE_BINDING_2D, &binding);
                    require(binding == static_cast<GLint>(work.shared_target(opendrip::SharedTarget::trail).texture) &&
                            raster.source_texture() == -1,
                            "world path composite did not retain the live texture for an unknown prior binding");
                }
                const auto& blend = raster.blend();
                const auto& factors = outline ? premultiplied : straight;
                require(blend && blend->enabled && blend->source == factors[0] && blend->destination == factors[1] &&
                        read_live_blend() == BlendReadback{true, factors}, "world path did not hand off blend state");
                raster.finish_textures();
                GLint unit = -1;
                glGetIntegerv(active_texture, &unit);
                require(unit == texture0, "world texture did not return to unit zero");
            }
        }
    }
    select_texture(static_cast<GLenum>(original_unit));
    require(world.stop() && work.stop(), "could not release the world path blend probe");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the world path blend probe");
}

void verify_player_tracer_handoff() {
    constexpr opendrip::FireballWarningMatrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    constexpr opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    const opendrip::PlayerTracer tracer{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, {1, 0, 0, 1}};
    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    const IndexedBlendRestore restore_blend;
    const opendrip::WorldDepthRestore restore_depth;
    const opendrip::WorldCullRestore restore_cull;
    const auto stencil = glIsEnabled(GL_STENCIL_TEST);
    constexpr BlendReadback straight{true, {GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA}};

    for (const bool drawable : {false, true}) {
        glDisable(GL_BLEND);
        glBlendFunc(GL_DST_ALPHA, GL_ONE);
        glEnable(GL_CULL_FACE);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_GREATER);
        const opendrip::WorldRasterScope raster(opendrip::WorldDepthState{false, GL_GREATER, false}, true, false);

        std::vector<HudRasterDraw> draws;
        struct CameraRestoreProbe {
            const std::vector<HudRasterDraw>& draws;
            std::size_t calls = 0;
            std::size_t draw_count = 0;
            DepthState depth{};
        } camera_restore{draws};
        const auto restore_camera = [](void* context) noexcept {
            auto& probe = *static_cast<CameraRestoreProbe*>(context);
            ++probe.calls;
            probe.draw_count = probe.draws.size();
            probe.depth = read_depth_state();
        };
        active_hud_raster_trace = &draws;
        const bool ok = world.draw_player_tracers(drawable ? std::vector{tracer, tracer}
                                                          : std::vector<opendrip::PlayerTracer>{},
                                                  camera, 54, {&camera_restore, restore_camera});
        active_hud_raster_trace = nullptr;
        require(ok && draws.size() == (drawable ? 2u : 0u), "unexpected admitted tracer draw count");
        require(camera_restore.calls == 1 && camera_restore.draw_count == draws.size() &&
                !camera_restore.depth.test && !camera_restore.depth.write,
                "tracer camera was not restored between line submission and depth resumption");
        for (const auto& draw : draws) {
            require(draw.primitive == GL_LINES && draw.blend == straight &&
                    draw.state == HudRasterState{GL_FALSE, GL_FALSE, stencil, GL_FALSE},
                    "unexpected tracer state at GL_LINES submission");
        }
        const auto& blend = raster.blend();
        const auto& depth = raster.depth();
        require(blend && blend->enabled && blend->source == GL_SRC_ALPHA && blend->destination == GL_ONE_MINUS_SRC_ALPHA &&
                depth && depth->test && depth->write && depth->function == GL_GREATER && read_live_blend() == straight &&
                hud_raster_state() == HudRasterState{GL_TRUE, GL_FALSE, stencil, GL_TRUE} &&
                read_depth_state().function == GL_GREATER, "unexpected tracer state after drawing");
    }
    require(world.stop() && work.stop(), "could not release tracer probe resources");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the tracer probe");
}

void APIENTRY record_player_compute_eye(GLuint x, GLuint y, GLuint z) {
    if (active_player_eye_trace) {
        using UniformLocation = GLint (APIENTRY*)(GLuint, const char*);
        using UniformValue = void (APIENTRY*)(GLuint, GLint, GLfloat*);
        const auto location = fragment_probe_proc<UniformLocation>("glGetUniformLocation");
        const auto value = fragment_probe_proc<UniformValue>("glGetUniformfv");
        GLint program = 0;
        glGetIntegerv(0x8b8d, &program); // GL_CURRENT_PROGRAM
        constexpr std::array names{"eye_height", "previous_eye_height", "partial"};
        std::array<float, names.size()> uniforms{-9.f, -9.f, -9.f};
        for (std::size_t index = 0; location && value && index < names.size(); ++index) {
            const auto slot = location(program, names[index]);
            if (slot != -1) {
                value(program, slot, &uniforms[index]);
            }
        }
        active_player_eye_trace->push_back(uniforms);
    }
    driver_dispatch_compute(x, y, z);
}

void verify_player_published_eye() {
    constexpr opendrip::FireballWarningMatrix identity{
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
    };
    const std::vector players{opendrip::PlayerSkeletonRecord{}};
    const opendrip::PlayerSkeletonSettings skeleton;
    const opendrip::PlayerBoxSettings box;
    const opendrip::PlayerModelSettings model;
    opendrip::PlayerSkeletonGpu gpu;
    gpu.initialize_input();
    gpu.publish(players, skeleton, box, model, 1.625f, -1.f, nullptr);
    require(gpu.published_count() == 1, "could not publish a player for the GPU eye probe");

    std::vector<std::array<float, 3>> trace;
    trace.reserve(3);
    active_player_eye_trace = &trace;
    gpu.prepare_frame({{}, identity, identity, 0.25f, true, 9.f}, 54, &box, &skeleton, true, nullptr);
    gpu.prepare_frame({{}, identity, identity, 0.75f, true, -6.f}, 54, &box, &skeleton, true, nullptr);
    gpu.publish(players, skeleton, box, model, 0.5f, 1.25f, nullptr);
    gpu.prepare_frame({{}, identity, identity, 0.75f, true, -6.f}, 54, &box, &skeleton, true, nullptr);
    active_player_eye_trace = nullptr;

    const std::vector<std::array<float, 3>> expected{{1.625f, 1.625f, 0.25f},
                                                    {1.625f, 1.625f, 0.75f},
                                                    {0.5f, 1.25f, 0.75f}};
    require(trace == expected, "GPU player eye uniforms changed without an input publication");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the GPU player eye probe");
}

void record_clear(GLenum attachment, GLbitfield mask = 0) {
    if (active_trace) {
        const auto index = active_trace->count++;
        if (index < active_trace->events.size()) {
            auto& event = active_trace->events[index];
            event = {attachment, framebuffer(), glIsEnabled(GL_SCISSOR_TEST), glIsEnabled(rasterizer_discard),
                     rectangle(GL_SCISSOR_BOX), rectangle(GL_VIEWPORT), hud_raster_state(), mask, {}, 1.0};
            glGetFloatv(GL_COLOR_CLEAR_VALUE, event.color_value.data());
            glGetDoublev(GL_DEPTH_CLEAR_VALUE, &event.depth_value);
        }
    }
}

void APIENTRY record_clear_buffer(GLenum buffer, GLint draw_buffer, const GLfloat* values) {
    record_clear(buffer);
    driver_clear_buffer(buffer, draw_buffer, values);
}

template<class Draw>
ClearTrace trace_clears(Draw draw) {
    ClearTrace trace;
    active_trace = &trace;
    const auto status = draw();
    active_trace = nullptr;
    require(status == OPENDRIP_OK, "HUD frame submission failed");
    return trace;
}

void verify_work_texture(GLuint texture) {
    GLint width = 0, height = 0, format = 0;
    glBindTexture(GL_TEXTURE_2D, texture);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &format);
    require(width == 30 && height == 24 && format == rgba16f, "unexpected filter texture storage");
}

void verify_frame_handoff(const WglSurface& surface) {
    constexpr auto frame_target = BlurFramebuffer::frame;
    constexpr auto standalone_target = BlurFramebuffer::standalone;
    GlBlurWork shared;
    require(shared.prepare_frame(40, 32) && shared.prepare_filter(40, 32, frame_target), "initial frame allocation failed");
    shared.bind(frame_target);
    const auto original_framebuffer = framebuffer();
    require(original_framebuffer != 0, "the work framebuffer was not bound");
    const auto first = shared.attach(0);
    require(first && shared.complete(), "the first world attachment was incomplete");
    const auto second = shared.attach(1);
    require(second && second != first && shared.complete(), "the second world attachment was incomplete");
    verify_work_texture(first);
    verify_work_texture(second);

    constexpr std::array<float, 4> marker{0.5f, 0.25f, 0.75f, 1.f};
    glBindTexture(GL_TEXTURE_2D, first);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_FLOAT, marker.data());
    require(shared.matches_frame(40, 32) && shared.prepare_filter(40, 32, frame_target), "same-size handoff failed");
    shared.bind(frame_target);
    require(framebuffer() == original_framebuffer && shared.attach(0) == first, "HUD replaced the world work target");
    std::array<float, 4> actual{};
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_FLOAT, actual.data());
    require(actual == marker, "same-size HUD handoff redefined a work texture");

    for (const auto texture : {first, second}) {
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, rgba16f, 29, 23, 0, GL_RGBA, GL_FLOAT, nullptr);
    }
    require(!shared.matches_frame(41, 32), "frame key used the reduced dimensions");
    require(shared.prepare_frame(41, 32) && shared.prepare_filter(41, 32, frame_target), "frame resize failed");
    shared.bind(frame_target);
    require(framebuffer() != 0 && framebuffer() != original_framebuffer, "the physical resize kept the old framebuffer");
    require(shared.attach(0) == first && shared.complete(), "the first work texture name changed on resize");
    require(shared.attach(1) == second && shared.complete(), "the second work texture name changed on resize");
    verify_work_texture(first);
    verify_work_texture(second);

    GlBlurWork standalone;
    require(standalone.prepare_filter(41, 32, standalone_target), "standalone filter allocation failed");
    standalone.bind(standalone_target);
    const auto independent = standalone.attach(0);
    require(independent != first && independent != second && standalone.complete(), "standalone work reused the frame textures");
    require(standalone.stop() && !glIsTexture(independent) && glIsTexture(first) && glIsTexture(second),
            "standalone release affected frame textures");
    const auto dc = wglGetCurrentDC();
    const auto other = wglCreateContext(dc);
    require(other != nullptr, "could not create an independent context");
    if (!wglMakeCurrent(dc, other)) {
        wglDeleteContext(other);
        throw std::runtime_error("could not make the independent context current");
    }
    const bool stopped_in_other_context = shared.stop();
    require(surface.make_current(), "could not restore the work context");
    require(wglDeleteContext(other) != FALSE, "could not release the independent context");
    require(!stopped_in_other_context && shared.matches_frame(41, 32) && glIsTexture(first) && glIsTexture(second),
            "wrong-context release discarded live frame resources");
    shared.bind(frame_target);
    require(shared.stop() && !framebuffer() && !glIsTexture(first) && !glIsTexture(second),
            "frame release leaked work targets");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the work target cycle");
}

constexpr std::array<GLint, 4> host_viewport{7, 9, 54, 40};
constexpr std::array<GLint, 4> host_clip{17, 13, 19, 23};
constexpr std::array<std::size_t, 3> shared_clear_counts{20, 10, 2};
constexpr std::array<std::size_t, 3> standalone_clear_counts{10, 6, 2};

void verify_allocation_trace(const ClearTrace& trace, const std::array<GLint, 4>& viewport,
                             GLboolean scissor, GLboolean discard, GLint blur_framebuffer,
                             const std::array<std::size_t, 3>& counts,
                             std::optional<HudRasterState> raster = std::nullopt) {
    const auto [colors, depths, stencils] = counts;
    require(trace.count == colors + depths + stencils && trace.count <= trace.events.size(),
            "unexpected number of target allocation clears");
    std::set<GLint> color, depth, stencil;
    for (std::size_t index = 0; index < trace.count; ++index) {
        const auto& event = trace.events[index];
        require(event.scissor == scissor && event.box == host_clip, "target clear used the wrong scissor");
        require(event.discard == discard, "target clear used the wrong rasterizer discard state");
        require(!raster || event.raster == *raster, "target allocation clear used the wrong raster state");
        require(event.viewport == viewport && event.framebuffer != 0, "target clear used the wrong target or viewport");
        switch (event.attachment) {
            case GL_COLOR: require(color.insert(event.framebuffer).second, "duplicate color clear"); break;
            case GL_DEPTH: require(depth.insert(event.framebuffer).second, "duplicate depth clear"); break;
            case GL_STENCIL: require(stencil.insert(event.framebuffer).second, "duplicate stencil clear"); break;
            default: require(false, "unexpected HUD clear attachment");
        }
    }
    require(color.size() == colors && depth.size() == depths && stencil.size() == stencils,
            "unexpected target allocation attachment counts");
    for (const auto name : depth) {
        require(color.count(name) && !stencil.count(name), "depth clear missed its color target");
    }
    for (const auto name : stencil) {
        require(color.count(name), "stencil clear missed its color target");
    }
    if (blur_framebuffer != 0) {
        require(color.count(blur_framebuffer) && !depth.count(blur_framebuffer) && !stencil.count(blur_framebuffer),
                "blur work framebuffer missed its color-only clear");
    }
}

void verify_shared_target_handoff() {
    using opendrip::SharedTarget;
    using opendrip::SharedTargetAccess;
    using BindFramebuffer = void (APIENTRY*)(GLenum, GLuint);
    using IsObject = GLboolean (APIENTRY*)(GLuint);
    const auto bind = reinterpret_cast<BindFramebuffer>(reinterpret_cast<void*>(wglGetProcAddress("glBindFramebuffer")));
    const auto get_attachment = reinterpret_cast<GetAttachment>(reinterpret_cast<void*>(
        wglGetProcAddress("glGetFramebufferAttachmentParameteriv")));
    const auto is_framebuffer = reinterpret_cast<IsObject>(reinterpret_cast<void*>(wglGetProcAddress("glIsFramebuffer")));
    const auto is_renderbuffer = reinterpret_cast<IsObject>(reinterpret_cast<void*>(wglGetProcAddress("glIsRenderbuffer")));
    require(get_attachment && is_framebuffer && is_renderbuffer, "could not load the attachment rollback probes");
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(opendrip_hud_gl_create(),
                                                                      opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create a HUD renderer for the shared target handoff");
    constexpr std::array<int, 2> size{56, 42};
    constexpr std::array<int, 2> resized{57, 42};
    const OpenDripHudGlFrameV1 frame{sizeof(frame), 0, 1, 0, nullptr, nullptr, nullptr, nullptr};
    const auto context = wglGetCurrentContext();
    const opendrip::WorldDepthRestore restore;
    GlBlurWork work;
    glViewport(host_viewport[0], host_viewport[1], host_viewport[2], host_viewport[3]);
    glScissor(host_clip[0], host_clip[1], host_clip[2], host_clip[3]);
    glEnable(GL_SCISSOR_TEST);
    glDisable(rasterizer_discard);
    glDepthMask(GL_TRUE);
    const auto incoming_depth = read_depth_state();
    GLuint host_texture = 0;
    glGenTextures(1, &host_texture);
    glBindTexture(GL_TEXTURE_2D, host_texture);
    GLuint expected_draw = 0, expected_read = 0;

    const auto verify_host = [&] {
        GLint read = -1, texture = -1;
        glGetIntegerv(read_framebuffer_binding, &read);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        require(wglGetCurrentContext() == context && static_cast<GLuint>(framebuffer()) == expected_draw &&
                    static_cast<GLuint>(read) == expected_read &&
                    texture == static_cast<GLint>(host_texture) && rectangle(GL_VIEWPORT) == host_viewport &&
                    glIsEnabled(GL_SCISSOR_TEST) && rectangle(GL_SCISSOR_BOX) == host_clip &&
                    !glIsEnabled(rasterizer_discard) && read_depth_state() == incoming_depth,
                "shared target access changed the host context or GL state");
    };
    const auto access = [&](const std::array<int, 2>& dimensions, SharedTargetAccess expected) {
        SharedTargetAccess result = SharedTargetAccess::failed;
        const auto trace = trace_clears([&] {
            result = work.access_shared_targets(dimensions);
            return OPENDRIP_OK;
        });
        require(result == expected, "unexpected shared target access result");
        verify_host();
        return trace;
    };
    const auto cold = access(size, SharedTargetAccess::rebuilt);
    verify_allocation_trace(cold, {0, 0, size[0], size[1]}, GL_TRUE, GL_FALSE,
                            work.shared_target(SharedTarget::blur_work).framebuffer, shared_clear_counts);

    const auto names = [&] {
        std::array<std::array<GLuint, 3>, static_cast<std::size_t>(SharedTarget::count)> result{};
        for (std::size_t index = 0; index < result.size(); ++index) {
            const auto& target = work.shared_target(static_cast<SharedTarget>(index));
            require(target.framebuffer && glIsTexture(target.texture), "a shared render target is missing");
            result[index] = {target.framebuffer, target.texture, target.auxiliary};
        }
        return result;
    };
    const auto old_names = names();
    const auto source = work.shared_target(SharedTarget::world_source);
    constexpr GLfloat marker_color[4]{0.2f, 0.4f, 0.6f, 0.8f};
    constexpr GLfloat marker_depth = 0.25f;
    bind(framebuffer_target, source.framebuffer);
    driver_clear_buffer(GL_COLOR, 0, marker_color);
    driver_clear_buffer(GL_DEPTH, 0, &marker_depth);
    bind(framebuffer_target, 0);
    const auto verify_marker = [&](const char* message) {
        std::array<GLubyte, 4> color{};
        GLfloat depth = -1.0f;
        bind(read_framebuffer_target, source.framebuffer);
        glReadPixels(host_clip[0] + 1, host_clip[1] + 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, color.data());
        glReadPixels(host_clip[0] + 1, host_clip[1] + 1, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
        bind(read_framebuffer_target, expected_read);
        require(color == std::array<GLubyte, 4>{51, 102, 153, 204} && std::abs(depth - marker_depth) < 1e-6f,
                message);
    };

    require(access({0, size[1]}, SharedTargetAccess::failed).count == 0 && names() == old_names,
            "an invalid size cleared or replaced valid targets");
    require(access(size, SharedTargetAccess::reused).count == 0 && names() == old_names,
            "retrying the current size rebuilt valid targets");
    const auto from_hud = trace_clears([&] {
        return opendrip::hud_gl_draw_window_frame(*hud, frame, work, size[0], size[1], nullptr, false);
    });
    verify_host();
    require(from_hud.count == 0 && names() == old_names, "HUD allocated a second set of same-size world targets");
    verify_marker("same-size HUD access cleared world color or depth");

    expected_draw = source.framebuffer;
    expected_read = work.shared_target(SharedTarget::hud_rows).framebuffer;
    bind(draw_framebuffer_target, expected_draw);
    bind(read_framebuffer_target, expected_read);
    AllocationFailureProbe failure{get_attachment};
    SharedTargetAccess failure_result = SharedTargetAccess::reused;
    const auto partial = trace_clears([&] {
        active_allocation_failure = &failure;
        failure_result = work.access_shared_targets(resized);
        active_allocation_failure = nullptr;
        return OPENDRIP_OK;
    });
    require(failure_result == SharedTargetAccess::failed && failure.count == failure.candidates.size() &&
                partial.count == (failure.candidates.size() - 1) * 2,
            "the resize did not fail after clearing the first three candidate targets");
    for (const auto& candidate : failure.candidates) {
        require(candidate.status == 0x8cd5 && candidate.framebuffer && candidate.texture && candidate.depth,
                "the rollback probe did not observe a complete candidate target");
        require(!is_framebuffer(candidate.framebuffer) && !glIsTexture(candidate.texture) &&
                    !is_renderbuffer(candidate.depth),
                "a partially allocated candidate leaked GL objects");
    }
    verify_host();
    require(names() == old_names && access(size, SharedTargetAccess::reused).count == 0,
            "a failed target rebuild replaced or invalidated the old target set");
    verify_marker("a failed target rebuild changed retained world color or depth");
    expected_draw = expected_read = 0;
    bind(framebuffer_target, 0);

    const auto rebuilt = access(resized, SharedTargetAccess::rebuilt);
    verify_allocation_trace(rebuilt, {0, 0, resized[0], resized[1]}, GL_TRUE, GL_FALSE,
                            work.shared_target(SharedTarget::blur_work).framebuffer, shared_clear_counts);
    const auto& new_source = work.shared_target(SharedTarget::world_source);
    require(new_source.width == resized[0] && new_source.height == resized[1] &&
                access(resized, SharedTargetAccess::reused).count == 0,
            "a valid resize after failure was not retained");
    hud.reset();
    require(work.stop(), "could not release shared handoff targets");
    glDeleteTextures(1, &host_texture);
    glDisable(GL_SCISSOR_TEST);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the shared target handoff");
}

void verify_failed_cold_context(const WglSurface& surface) {
    using opendrip::SharedTargetAccess;
    const auto get_attachment = reinterpret_cast<GetAttachment>(reinterpret_cast<void*>(
        wglGetProcAddress("glGetFramebufferAttachmentParameteriv")));
    require(get_attachment != nullptr, "could not load the cold allocation probe");
    GlBlurWork work;
    AllocationFailureProbe failure{get_attachment};
    active_allocation_failure = &failure;
    const auto failed = work.access_shared_targets({8, 8});
    active_allocation_failure = nullptr;
    require(failed == SharedTargetAccess::failed && failure.count == failure.candidates.size(),
            "the cold allocation did not reach the injected failure");

    const auto dc = wglGetCurrentDC();
    const auto other = wglCreateContext(dc);
    require(other != nullptr, "could not create a context to retry the cold allocation");
    if (!wglMakeCurrent(dc, other)) {
        wglDeleteContext(other);
        throw std::runtime_error("could not make the retry context current");
    }
    const auto rebuilt = work.access_shared_targets({8, 8});
    const bool stopped = work.stop();
    const auto error = glGetError();
    const bool restored = surface.make_current();
    if (!restored) {
        wglMakeCurrent(nullptr, nullptr);
    }
    const bool deleted = wglDeleteContext(other) != FALSE;
    require(restored && deleted, "could not restore the original context after the retry");
    require(rebuilt == SharedTargetAccess::rebuilt && stopped && error == GL_NO_ERROR,
            "a failed cold allocation pinned the shared targets to the first context");
}

void verify_world_target_clear_values() {
    using opendrip::SharedTarget;
    using opendrip::SharedTargetAccess;
    using BindFramebuffer = void (APIENTRY*)(GLenum, GLuint);
    const auto bind = fragment_probe_proc<BindFramebuffer>("glBindFramebuffer");
    const auto get_attachment = fragment_probe_proc<GetAttachment>("glGetFramebufferAttachmentParameteriv");
    require(bind && get_attachment, "could not load the world target clear probes");

    constexpr std::array<int, 2> size{56, 42}, resized{57, 42};
    constexpr std::array<float, 2> logical{56.0f, 42.0f};
    constexpr std::array<float, 4> transparent{}, live{1.0f, 0.0f, 1.0f, 0.0f};
    constexpr std::array<float, 4> cached{0.75f, 0.5f, 0.25f, 0.125f};
    constexpr GLdouble initial_depth = 0.375, later_depth = 0.625;
    constexpr GLbitfield color_depth = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT;
    auto host_cache = cached;
    const opendrip::GlClearColorCache cache{
        &host_cache,
        [](void* context, std::array<float, 4>& color) {
            color = *static_cast<std::array<float, 4>*>(context);
            return true;
        },
        [](void* context, const std::array<float, 4>& color) {
            *static_cast<std::array<float, 4>*>(context) = color;
            return true;
        },
    };

    const auto color_value = [] {
        std::array<float, 4> value{};
        glGetFloatv(GL_COLOR_CLEAR_VALUE, value.data());
        return value;
    };
    const auto original_color = color_value();
    const auto original_depth = read_depth_state().clear_value;
    const auto original_draw = framebuffer();
    GLint original_read = 0;
    glGetIntegerv(read_framebuffer_binding, &original_read);
    const auto restore_bindings = [&] {
        bind(draw_framebuffer_target, static_cast<GLuint>(original_draw));
        bind(read_framebuffer_target, static_cast<GLuint>(original_read));
    };
    const auto original_scissor = glIsEnabled(GL_SCISSOR_TEST);
    const auto original_discard = glIsEnabled(rasterizer_discard);
    std::array<GLboolean, 4> original_color_mask{};
    glGetBooleanv(GL_COLOR_WRITEMASK, original_color_mask.data());
    const opendrip::WorldDepthRestore restore_depth;
    glDisable(GL_SCISSOR_TEST);
    glDisable(rasterizer_discard);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);

    GlBlurWork main_work;
    require(main_work.access_shared_targets(size) == SharedTargetAccess::rebuilt,
            "could not allocate a main framebuffer for the terminal world clear");
    const auto main = main_work.shared_target(SharedTarget::world_source).framebuffer;
    GlBlurWork work;
    opendrip::WorldBoxGl world(work);
    constexpr opendrip::FireballWarningMatrix identity{
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
    };
    const opendrip::FireballWarningCamera camera{{}, identity, identity, 0.0f};
    auto culled = centered_drop({1.0f, 0.0f, 0.0f});
    culled.bounds_min[0] += 16.0;
    culled.bounds_max[0] += 16.0;
    const std::vector drops{culled};
    const auto draw = [&](bool outlined) {
        bool drawn = false;
        const auto trace = trace_clears([&] {
            const auto style = opendrip::dropped_item_box_style(1, outlined ? 1 : 0);
            drawn = world.draw_dropped_items(drops, camera, {}, style, size, logical);
            return OPENDRIP_OK;
        });
        require(drawn, "could not submit the world target clear probe");
        return trace;
    };

    const auto set_incoming_values = [&] {
        host_cache = cached;
        glClearColor(live[0], live[1], live[2], live[3]);
        glClearDepth(initial_depth);
    };
    const auto verify_live_values = [&](const std::array<float, 4>& color, GLdouble depth, const char* message) {
        require(color_value() == color && read_depth_state().clear_value == depth, message);
    };
    const auto verify_failed_allocation = [&](const std::array<int, 2>& dimensions) {
        set_incoming_values();
        {
            opendrip::WorldRenderScope frame(work, dimensions, main, &cache);
            AllocationFailureProbe failure{get_attachment};
            active_allocation_failure = &failure;
            const auto result = work.access_shared_targets(dimensions);
            active_allocation_failure = nullptr;
            require(result == SharedTargetAccess::failed && failure.count == failure.candidates.size(),
                    "world target allocation did not reach the injected failure");
            verify_live_values(live, initial_depth, "failed world allocation changed the live clear values");
            frame.publish_clear_values();
        }
        verify_live_values(live, initial_depth, "failed world allocation leaked clear values on dispatch exit");
        require(host_cache == cached, "failed world allocation changed the cached clear color");
    };
    const auto verify_terminal = [&](opendrip::WorldRenderScope& frame, GLdouble expected_depth) {
        const auto incoming_cull = glIsEnabled(GL_CULL_FACE);
        glDisable(GL_CULL_FACE);
        opendrip::prepare_world_depth_clear();
        frame.publish_clear_values();
        frame.restore_main_framebuffer(true);
        const auto trace = trace_clears([] {
            blur_work_fixture::clear(GL_DEPTH_BUFFER_BIT);
            return OPENDRIP_OK;
        });
        const auto& event = trace.events[0];
        require(trace.count == 1 && event.mask == GL_DEPTH_BUFFER_BIT &&
                    event.framebuffer == static_cast<GLint>(main) && event.depth_value == expected_depth,
                "terminal world clear used the wrong framebuffer, mask, or inherited depth");
        require(event.raster[1] == GL_TRUE, "terminal world clear did not reenable face culling");
        GLfloat depth = -1.0f;
        glReadPixels(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
        require(std::abs(depth - expected_depth) < 1e-6, "terminal world clear missed the main depth buffer");
        (incoming_cull ? glEnable : glDisable)(GL_CULL_FACE);
    };

    verify_failed_allocation(size);
    require(!work.matches_frame(size[0], size[1]), "failed cold world allocation retained a target");
    {
        const opendrip::WorldDepthRestore depth;
        opendrip::WorldRenderScope frame(work, size, main, &cache);
        world.begin_frame(size);
        const auto cold = draw(false);
        require(cold.count == 32, "cold world allocation missed an attachment clear");
        for (std::size_t index = 0; index < cold.count; ++index) {
            const auto& event = cold.events[index];
            require(event.mask & GL_COLOR_BUFFER_BIT, "cold world allocation used a separate attachment clear");
            require(event.color_value == transparent && event.depth_value == 1.0,
                    "cold world allocation did not clear with live transparent color and far depth");
            if (event.attachment != GL_COLOR) {
                require(index > 0 && cold.events[index - 1].mask == event.mask &&
                            cold.events[index - 1].framebuffer == event.framebuffer &&
                            cold.events[index - 1].attachment == GL_COLOR,
                        "cold world allocation split the clear for one target");
            }
        }
        verify_live_values(transparent, 1.0, "cold world allocation did not leave the target clear values live");

        glClearDepth(later_depth);
        require(draw(false).count == 0, "same-size world access cleared an existing target");
        frame.set_framebuffer(work.shared_target(SharedTarget::world_source).framebuffer);
        verify_terminal(frame, later_depth);
    }
    verify_live_values(transparent, later_depth, "world dispatch did not retain the latest depth clear value");
    require(host_cache == transparent, "cold world allocation did not publish the cached clear color");

    const auto source = work.shared_target(SharedTarget::world_source).framebuffer;
    bind(framebuffer_target, source);
    constexpr GLfloat marker_depth = 0.25f;
    driver_clear_buffer(GL_COLOR, 0, transparent.data());
    driver_clear_buffer(GL_DEPTH, 0, &marker_depth);
    restore_bindings();
    glClearColor(live[0], live[1], live[2], live[3]);
    {
        const opendrip::WorldDepthRestore depth;
        opendrip::WorldRenderScope frame(work, size, main, &cache);
        world.begin_frame(size);
        const auto warm = draw(true);
        require(warm.count == 2 && warm.events[0].attachment == GL_COLOR && warm.events[1].attachment == GL_DEPTH,
                "warm world draw did not clear exactly its source color and depth");
        for (std::size_t index = 0; index < warm.count; ++index) {
            const auto& event = warm.events[index];
            require(event.mask == color_depth && event.framebuffer == static_cast<GLint>(source) &&
                        event.color_value == live && event.depth_value == 1.0,
                    "warm source clear ignored the current color or failed to seed far depth");
        }
        verify_terminal(frame, 1.0);
    }
    verify_live_values(live, 1.0, "warm world dispatch did not retain the target clear values");
    require(host_cache == transparent, "warm world draw replaced the transparent cached color with the live color");

    const auto verify_source = [&] {
        bind(read_framebuffer_target, source);
        std::array<GLubyte, 4> color{};
        GLfloat depth = -1.0f;
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, color.data());
        glReadPixels(0, 0, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
        bind(read_framebuffer_target, static_cast<GLuint>(original_read));
        require(color == std::array<GLubyte, 4>{255, 0, 255, 0} && depth == 1.0f,
                "warm world clear did not leave the inherited color and far depth in the source target");
    };
    verify_source();
    verify_failed_allocation(resized);
    require(work.matches_frame(size[0], size[1]) && work.shared_target(SharedTarget::world_source).framebuffer == source,
            "failed world resize replaced the live target set");
    {
        const opendrip::WorldRenderScope frame(work, size, main, &cache);
        require(work.access_shared_targets(size) == SharedTargetAccess::reused,
                "the world could not reuse its live targets after the failed resize");
    }
    verify_source();
    require(world.stop() && work.stop() && main_work.stop(), "could not release world clear probe targets");
    glClearColor(original_color[0], original_color[1], original_color[2], original_color[3]);
    glClearDepth(original_depth);
    glColorMask(original_color_mask[0], original_color_mask[1], original_color_mask[2], original_color_mask[3]);
    (original_scissor ? glEnable : glDisable)(GL_SCISSOR_TEST);
    (original_discard ? glEnable : glDisable)(rasterizer_discard);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the world target clear probe");
}

struct WarmClearProbe {
    static constexpr GLint x = host_clip[0] + 1, y = host_clip[1] + 1;
    static constexpr std::array<GLubyte, 4> seed_pixel{51, 102, 153, 204};
    static constexpr GLfloat seed_depth = 0.25f;
    static constexpr GLubyte seed_stencil = 0xab;

    bool seed = true;
    std::array<GLubyte, 4> pixel{};
    GLfloat depth = -1.0f;
    GLubyte stencil = 0xff;

    static int stage(void* context, OpenDripHudLayer layer) {
        if (layer == OPENDRIP_HUD_ROWS) {
            auto& probe = *static_cast<WarmClearProbe*>(context);
            if (probe.seed) {
                constexpr GLfloat color[]{0.2f, 0.4f, 0.6f, 0.8f};
                driver_clear_buffer(GL_COLOR, 0, color);
                driver_clear_buffer(GL_DEPTH, 0, &seed_depth);
            }
            glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, probe.pixel.data());
            glReadPixels(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &probe.depth);
        }
        return 1;
    }

    static int scene(void* context) {
        auto& probe = *static_cast<WarmClearProbe*>(context);
        if (probe.seed) {
            glClearStencil(seed_stencil);
            glClear(GL_STENCIL_BUFFER_BIT);
            glClearStencil(0);
        }
        glReadPixels(x, y, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, &probe.stencil);
        return 1;
    }
};

void verify_window_clear_state() {
    using BindFramebuffer = void (APIENTRY*)(GLenum, GLuint);
    const auto bind = reinterpret_cast<BindFramebuffer>(reinterpret_cast<void*>(wglGetProcAddress("glBindFramebuffer")));
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> renderer(opendrip_hud_gl_create(),
                                                                           opendrip_hud_gl_destroy);
    require(renderer != nullptr, "could not create a HUD renderer");
    GlBlurWork work;
    const OpenDripHudGlFrameV1 frame{sizeof(frame), 0, 1, 0, nullptr, nullptr, nullptr, nullptr};
    glViewport(host_viewport[0], host_viewport[1], host_viewport[2], host_viewport[3]);
    glScissor(host_clip[0], host_clip[1], host_clip[2], host_clip[3]);
    glReadBuffer(GL_BACK);
    glEnable(GL_SCISSOR_TEST);
    glEnable(rasterizer_discard);
    const auto set_raster = [](const HudRasterState& state) {
        (state[0] ? glEnable : glDisable)(GL_DEPTH_TEST);
        (state[1] ? glEnable : glDisable)(GL_CULL_FACE);
        (state[2] ? glEnable : glDisable)(GL_STENCIL_TEST);
        glDepthMask(state[3]);
    };
    const auto original_raster = hud_raster_state();
    const auto verify_host_state = [](GLboolean discard, const std::array<GLint, 4>& viewport) {
        GLint read = -1;
        glGetIntegerv(read_framebuffer_binding, &read);
        require(glIsEnabled(GL_SCISSOR_TEST) && rectangle(GL_SCISSOR_BOX) == host_clip,
                "HUD frame changed the host scissor");
        require(glIsEnabled(rasterizer_discard) == discard, "HUD frame changed the host rasterizer discard state");
        require(framebuffer() == 0 && read == 0 && rectangle(GL_VIEWPORT) == viewport,
                "HUD frame returned the wrong framebuffer or viewport");
    };
    constexpr std::array<GLfloat, 4> host_color{0.25f, 0.5f, 0.75f, 1.0f};
    constexpr GLdouble host_depth = 0.375;
    const auto window_frame = [&](const OpenDripHudGlFrameV1& input, int width, int height,
                                  const std::array<GLint, 4>& viewport = host_viewport) {
        glViewport(host_viewport[0], host_viewport[1], host_viewport[2], host_viewport[3]);
        glClearDepth(host_depth);
        const auto discard = glIsEnabled(rasterizer_discard);
        const auto raster = hud_raster_state();
        const auto trace = trace_clears([&] {
            return opendrip::hud_gl_draw_window_frame(*renderer, input, work, width, height, nullptr, false);
        });
        verify_host_state(discard, viewport);
        require(hud_raster_state() == raster, "window HUD clear did not restore the host raster state");
        return trace;
    };
    const auto work_framebuffer = [&](int width, int height) {
        require(work.matches_frame(width, height), "HUD frame did not initialize blur work");
        work.bind(BlurFramebuffer::frame);
        const auto name = framebuffer();
        bind(framebuffer_target, 0);
        require(name != 0, "HUD frame did not bind its blur target");
        return name;
    };
    std::array<GLfloat, 4> original_color{};
    GLdouble original_depth = 1.0;
    glGetFloatv(GL_COLOR_CLEAR_VALUE, original_color.data());
    glGetDoublev(GL_DEPTH_CLEAR_VALUE, &original_depth);
    glClearColor(host_color[0], host_color[1], host_color[2], host_color[3]);
    glClearDepth(host_depth);
    const auto verify_clear_values = [&](GLdouble expected_depth) {
        std::array<GLfloat, 4> color{};
        GLdouble depth = 0.0;
        glGetFloatv(GL_COLOR_CLEAR_VALUE, color.data());
        glGetDoublev(GL_DEPTH_CLEAR_VALUE, &depth);
        require(color == host_color && depth == expected_depth, "HUD returned the wrong live clear values");
    };
    const auto verify_cold_clear_masks = [&](const ClearTrace& trace) {
        std::array<std::size_t, 3> masks{};
        for (std::size_t index = 0; index < trace.count; ++index) {
            const auto& event = trace.events[index];
            require(event.color_value == std::array<GLfloat, 4>{} && event.depth_value == 1.0,
                    "window HUD allocation used the wrong live clear values");
            switch (event.mask) {
                case GL_COLOR_BUFFER_BIT: ++masks[0]; break;
                case GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT: ++masks[1]; break;
                case GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT: ++masks[2]; break;
                default: require(false, "window HUD allocation split a target clear");
            }
        }
        require(masks == std::array<std::size_t, 3>{8, 20, 4}, "unexpected window HUD allocation clear masks");
        verify_clear_values(1.0);
    };

    constexpr HudRasterState all_tests{GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    set_raster(all_tests);
    const auto cold = window_frame(frame, 56, 42, {0, 0, 56, 42});
    const auto first_work = work_framebuffer(56, 42);
    verify_allocation_trace(cold, {0, 0, 56, 42}, GL_TRUE, GL_TRUE, first_work, shared_clear_counts, all_tests);
    verify_cold_clear_masks(cold);
    require(window_frame(frame, 56, 42).count == 0 && work_framebuffer(56, 42) == first_work,
            "same-size HUD frame cleared its targets");
    verify_clear_values(host_depth);
    require(window_frame(frame, 56, 4).count == 0, "small HUD frame cleared a layer");
    verify_clear_values(host_depth);
    const auto resized = window_frame(frame, 57, 42, {0, 0, 57, 42});
    const auto resized_work = work_framebuffer(57, 42);
    require(resized_work != first_work, "HUD resize kept the old blur target");
    verify_allocation_trace(resized, {0, 0, 57, 42}, GL_TRUE, GL_TRUE, resized_work, shared_clear_counts, all_tests);
    verify_cold_clear_masks(resized);
    set_raster(original_raster);

    WarmClearProbe probe;
    OpenDripHudGlFrameV1 refresh{sizeof(refresh), 100, 0, 0, &probe,
                                  WarmClearProbe::stage, nullptr, WarmClearProbe::scene};
    glClearStencil(0);
    for (const GLboolean discard : {GL_FALSE, GL_TRUE, GL_FALSE}) {
        (discard ? glEnable : glDisable)(rasterizer_discard);
        probe.pixel.fill(0xff);
        probe.depth = -1.0f;
        probe.stencil = 0xff;
        const auto trace = window_frame(refresh, 57, 42);
        require(trace.count == 10, "unexpected number of warm HUD clears");
        verify_clear_values(1.0);
        for (std::size_t index = 0; index < trace.count; ++index) {
            require(trace.events[index].discard == discard, "warm HUD clear used the wrong rasterizer discard state");
        }
        const bool expect_seed = probe.seed || discard;
        require(probe.pixel == (expect_seed ? WarmClearProbe::seed_pixel : std::array<GLubyte, 4>{}) &&
                std::abs(probe.depth - (expect_seed ? WarmClearProbe::seed_depth : 1.0f)) < 1e-6f &&
                probe.stencil == (expect_seed ? WarmClearProbe::seed_stencil : 0),
                "warm HUD clear did not preserve or update its attachments as expected");
        if (probe.seed) {
            const auto present_pixel = [&](GLboolean discard_output) {
                glDisable(rasterizer_discard);
                constexpr GLfloat black[4]{};
                driver_clear_buffer(GL_COLOR, 0, black);
                if (discard_output) {
                    glEnable(rasterizer_discard);
                }
                require(window_frame(refresh, 57, 42).count == 0, "cached HUD presentation cleared a layer");
                std::array<GLubyte, 4> pixel{};
                // Both warm composites map the full texture into the host viewport.
                glReadPixels(host_clip[0] + 13, host_clip[1] + 19, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
                return std::array{pixel[0], pixel[1], pixel[2]};
            };
            require(present_pixel(GL_TRUE) == std::array<GLubyte, 3>{}, "cached HUD presentation ignored rasterizer discard");
            const auto presented = present_pixel(GL_FALSE);
            for (std::size_t channel = 0; channel < presented.size(); ++channel) {
                require(std::abs(presented[channel] - WarmClearProbe::seed_pixel[channel]) <= 1,
                        "cached HUD presentation did not draw the seeded rows");
            }
        }
        probe.seed = false;
        refresh.time_ms += 100;
    }

    using opendrip::SharedTarget;
    using LayerClear = std::pair<SharedTarget, GLenum>;
    constexpr LayerClear before_filter[]{
        {SharedTarget::hud_rows, GL_COLOR}, {SharedTarget::hud_rows, GL_DEPTH},
        {SharedTarget::hud_elements, GL_COLOR}, {SharedTarget::hud_elements, GL_DEPTH},
        {SharedTarget::hud_foreground, GL_COLOR}, {SharedTarget::hud_foreground, GL_DEPTH},
    };
    constexpr LayerClear after_filter[]{
        {SharedTarget::hud_combined, GL_COLOR}, {SharedTarget::hud_combined, GL_DEPTH},
        {SharedTarget::hud_scene_effect, GL_COLOR}, {SharedTarget::hud_scene_effect, GL_STENCIL},
    };
    constexpr HudRasterState before{GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE};
    set_raster(before);
    constexpr std::array<GLfloat, 4> transparent{};
    const auto set_foreground_clear_color = +[](void*, OpenDripHudLayer layer) -> int {
        if (layer == OPENDRIP_HUD_FOREGROUND) {
            glClearColor(0.125f, 0.25f, 0.5f, 0.75f);
        }
        return 1;
    };
    constexpr std::array<GLfloat, 4> foreground_clear_color{0.125f, 0.25f, 0.5f, 0.75f};
    OpenDripHudGlFrameV1 raster_frame{sizeof(raster_frame), 1000, 0, 0, nullptr, nullptr, nullptr, nullptr};
    for (const std::uint8_t effects : {0, 1}) {
        raster_frame.effects = effects;
        raster_frame.draw_text = effects ? set_foreground_clear_color : nullptr;
        const auto trace = window_frame(raster_frame, 57, 42, effects ? std::array<GLint, 4>{0, 0, 57, 42}
                                                                    : host_viewport);
        raster_frame.time_ms += 1000;
        require(trace.count == std::size(before_filter) + std::size(after_filter) + 2 * effects,
                "unexpected number of window HUD raster clears");
        std::size_t index = 0;
        const auto verify_clear = [&](const LayerClear& expected, const HudRasterState& raster,
                                      const std::array<GLfloat, 4>& color) {
            const auto [layer, attachment] = expected;
            const auto& event = trace.events[index++];
            const auto target = static_cast<GLint>(work.shared_target(layer).framebuffer);
            require(event.attachment == attachment && event.framebuffer == target && event.raster == raster,
                    "window HUD layer clear did not inherit its scheduled raster state");
            const GLbitfield mask = layer == SharedTarget::hud_scene_effect ? GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT
                            : layer == SharedTarget::hud_blur_source || layer == SharedTarget::hud_blur
                                ? GL_COLOR_BUFFER_BIT : GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT;
            require(event.mask == mask && event.color_value == color && event.depth_value == 1.0,
                    "window HUD layer clear used the wrong mask or live clear values");
        };
        for (const auto& entry : before_filter) {
            verify_clear(entry, before, transparent);
        }
        if (effects) {
            verify_clear({SharedTarget::hud_blur_source, GL_COLOR}, before, foreground_clear_color);
            verify_clear({SharedTarget::hud_blur, GL_COLOR}, before, foreground_clear_color);
        }
        for (const auto& entry : after_filter) {
            const bool scene = entry.first == SharedTarget::hud_scene_effect;
            const HudRasterState raster{!effects && !scene, !effects, GL_TRUE, effects || scene};
            verify_clear(entry, raster, effects ? foreground_clear_color : transparent);
        }
        verify_clear_values(1.0);
    }

    glEnable(rasterizer_discard);
    glViewport(host_viewport[0], host_viewport[1], host_viewport[2], host_viewport[3]);
    glClearDepth(host_depth);
    const auto standalone = trace_clears([&] { return opendrip_hud_gl_draw_frame(renderer.get(), &frame); });
    constexpr HudRasterState isolated{GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE};
    verify_allocation_trace(standalone, host_viewport, GL_FALSE, GL_FALSE, 0, standalone_clear_counts, isolated);
    verify_host_state(GL_TRUE, host_viewport);
    require(hud_raster_state() == before, "standalone HUD clear did not restore the host raster state");
    verify_clear_values(host_depth);
    glClearColor(original_color[0], original_color[1], original_color[2], original_color[3]);
    glClearDepth(original_depth);
    set_raster(original_raster);
    glDisable(rasterizer_discard);
    glDisable(GL_SCISSOR_TEST);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the HUD clear trace");
}

void verify_window_clear_color_cache() {
    struct CacheProbe {
        std::array<float, 4> color{};
        bool read_ok = true, write_ok = true;
        int reads = 0, writes = 0;

        static bool read(void* context, std::array<float, 4>& color) {
            auto& cache = *static_cast<CacheProbe*>(context);
            ++cache.reads;
            color = cache.color;
            return cache.read_ok;
        }

        static bool write(void* context, const std::array<float, 4>& color) {
            auto& cache = *static_cast<CacheProbe*>(context);
            ++cache.writes;
            if (!cache.write_ok) {
                return false;
            }
            cache.color = color;
            return true;
        }
    } probe;
    const opendrip::GlClearColorCache cache{&probe, CacheProbe::read, CacheProbe::write};
    const std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(opendrip_hud_gl_create(),
                                                                              opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create a HUD renderer for the clear cache probe");
    GlBlurWork work;
    constexpr std::array<float, 4> live{0.125f, 0.25f, 0.5f, 0.75f};
    constexpr std::array<float, 4> cached{0.75f, 0.5f, 0.25f, 0.125f};
    constexpr std::array<float, 4> transparent{};
    constexpr double live_depth = 0.375;
    std::array<float, 4> host_color{};
    double host_depth = 1.0;
    glGetFloatv(GL_COLOR_CLEAR_VALUE, host_color.data());
    glGetDoublev(GL_DEPTH_CLEAR_VALUE, &host_depth);
    const auto verify_live = [](const std::array<float, 4>& expected_color, double expected_depth) {
        std::array<float, 4> color{};
        double depth = 0.0;
        glGetFloatv(GL_COLOR_CLEAR_VALUE, color.data());
        glGetDoublev(GL_DEPTH_CLEAR_VALUE, &depth);
        require(color == expected_color && depth == expected_depth, "HUD clear values escaped with the wrong state");
    };
    const auto run = [&](uint64_t time, bool legacy, const std::array<float, 4>& clear_color,
                         const std::array<float, 4>& final_color, double final_depth) {
        glClearColor(live[0], live[1], live[2], live[3]);
        glClearDepth(live_depth);
        const OpenDripHudGlFrameV1 frame{sizeof(frame), time, 1, 0, nullptr, nullptr, nullptr, nullptr};
        const auto trace = trace_clears([&] {
            return opendrip::hud_gl_draw_window_frame(*hud, frame, work, 56, 42, nullptr, legacy, &cache);
        });
        for (std::size_t index = 0; index < trace.count; ++index) {
            require(trace.events[index].color_value == clear_color && trace.events[index].depth_value == 1.0,
                    "HUD clear ignored the legacy cached color or live depth");
        }
        verify_live(final_color, final_depth);
        return trace.count;
    };

    probe.color[1] = -0.0f;
    require(run(0, true, live, live, 1.0) == 32 && probe.color == transparent && std::signbit(probe.color[1]),
            "cold HUD clear overwrote the live color or signed zero in the host cache");
    probe.color = cached;
    require(run(0, true, live, live, live_depth) == 0 && probe.color == cached && probe.reads == 2 && probe.writes == 2,
            "reused HUD frame skipped its legacy cache handoff");
    require(run(1000, true, transparent, transparent, 1.0) != 0 && probe.color == transparent &&
            probe.reads == 3 && probe.writes == 3, "warm HUD clear did not publish its cached color");
    probe.read_ok = false;
    probe.color = cached;
    require(run(2000, true, transparent, live, 1.0) != 0 && probe.color == cached &&
            probe.reads == 4 && probe.writes == 3, "failed legacy read did not fall back to live GL");
    probe.read_ok = true;
    probe.write_ok = false;
    require(run(3000, true, transparent, live, 1.0) != 0 && probe.color == cached &&
            probe.reads == 5 && probe.writes == 4, "failed legacy write did not restore the live clear color");
    require(run(4000, false, transparent, live, 1.0) != 0 && probe.color == cached &&
            probe.reads == 5 && probe.writes == 4, "modern HUD used the legacy cache bridge");

    probe.write_ok = true;
    glClearDepth(live_depth);
    const OpenDripHudGlFrameV1 failed{sizeof(failed), 5000, 1, 0, nullptr,
                                    [](void*, OpenDripHudLayer) { return 0; }, nullptr, nullptr};
    require(opendrip::hud_gl_draw_window_frame(*hud, failed, work, 56, 42, nullptr, true, &cache) == OPENDRIP_HOST_FAILURE &&
            probe.color == cached && probe.reads == 6 && probe.writes == 4, "failed HUD stage published its legacy clear cache");
    verify_live(live, live_depth);
    glClearColor(host_color[0], host_color[1], host_color[2], host_color[3]);
    glClearDepth(host_depth);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the HUD clear cache probe");
}

void verify_hud_default_draw_buffers() {
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> renderer(opendrip_hud_gl_create(),
                                                                           opendrip_hud_gl_destroy);
    require(renderer != nullptr, "could not create a HUD draw-buffer renderer");
    GlBlurWork work;
    const auto stage = +[](void*, OpenDripHudLayer layer) {
        if (layer == OPENDRIP_HUD_COMBINED) {
            constexpr GLfloat green[] = {0, 1, 0, 1};
            driver_clear_buffer(GL_COLOR, 0, green);
        }
        return 1;
    };
    const OpenDripHudGlFrameV1 frame{sizeof(frame), 100, 1, 0, nullptr, stage, nullptr, nullptr};
    const auto draw = [&] {
        return opendrip::hud_gl_draw_window_frame(*renderer, frame, work, 64, 64, nullptr, false);
    };
    glViewport(0, 0, 64, 64);
    glReadBuffer(GL_BACK);
    glDrawBuffer(GL_BACK);
    require(draw() == OPENDRIP_OK, "could not seed cached HUD color");

    const auto verify = [&](std::optional<bool> writes_back) {
        const auto selected = hud_draw_buffers();
        std::vector<DrawBufferSelection> draws;
        active_hud_output_trace = &draws;
        const auto result = draw();
        active_hud_output_trace = nullptr;
        require(result == OPENDRIP_OK, "cached HUD draw failed for selected default buffers");
        require(draws == std::vector<DrawBufferSelection>(2, selected),
                "HUD presentation changed the default draw buffers during submission");
        require(hud_draw_buffers() == selected, "HUD presentation changed the caller's default draw buffers");
        if (writes_back) {
            std::array<GLubyte, 4> pixel{};
            glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
            require(pixel[0] == 0 && pixel[1] == (*writes_back ? 255 : 0) && pixel[2] == 0,
                    "HUD used the back buffer contrary to the default draw selection");
        }
    };
    for (const GLenum selection : {GL_NONE, GL_FRONT, GL_BACK, GL_FRONT_AND_BACK}) {
        constexpr GLfloat black[] = {0, 0, 0, 1};
        glDrawBuffer(GL_BACK);
        driver_clear_buffer(GL_COLOR, 0, black);
        glDrawBuffer(selection);
        verify(selection == GL_BACK || selection == GL_FRONT_AND_BACK);
    }

    using DrawBuffers = void (APIENTRY*)(GLsizei, const GLenum*);
    const auto set = reinterpret_cast<DrawBuffers>(reinterpret_cast<void*>(wglGetProcAddress("glDrawBuffers")));
    require(set != nullptr, "missing draw-buffer selection entry");
    constexpr std::array<GLenum, 4> sparse{GL_NONE, GL_FRONT_LEFT, GL_NONE, GL_BACK_LEFT};
    set(static_cast<GLsizei>(sparse.size()), sparse.data());
    require(glGetError() == GL_NO_ERROR, "could not seed sparse default draw buffers");
    verify(std::nullopt);
    glDrawBuffer(GL_BACK);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in default draw-buffer replay");

    constexpr GLfloat clear[] = {0, 0, 0, 1};
    driver_clear_buffer(GL_COLOR, 0, clear);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    const auto wireframe = draw();
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    require(wireframe == OPENDRIP_OK, "cached HUD wireframe presentation failed");
    const auto has_green = [](int x, int y) {
        std::array<GLubyte, 9 * 4> pixels{};
        glReadPixels(x - 1, y - 1, 3, 3, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        for (std::size_t i = 1; i < pixels.size(); i += 4) {
            if (pixels[i] != 0) {
                return true;
            }
        }
        return false;
    };
    require(has_green(20, 43) && !has_green(20, 20),
            "cached HUD presentation missed the projected strip's descending diagonal");

    driver_clear_buffer(GL_COLOR, 0, clear);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    std::vector<DrawBufferSelection> filter_draws;
    active_hud_output_trace = &filter_draws;
    const auto source = work.shared_target(opendrip::SharedTarget::hud_combined).texture;
    const auto filter = opendrip_hud_gl_draw_blur(renderer.get(), source, 1, 0.0f);
    active_hud_output_trace = nullptr;
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    require(filter == OPENDRIP_OK && filter_draws.size() == 1,
            "HUD filter did not present its indexed strip");
    require(has_green(20, 20) && !has_green(20, 43),
            "HUD filter missed the clip-space strip's ascending diagonal");
}

void verify_hud_frame_raster_policy() {
    struct Probe {
        OpenDripHudGl* renderer;
        bool row_background = false;
        GLuint scene = 0;
        GLint expected_rows = 0;

        static int stage(void* context, OpenDripHudLayer layer) {
            const auto& probe = *static_cast<Probe*>(context);
            if (layer == OPENDRIP_HUD_ROWS && probe.expected_rows) {
                // A callback can leave a different target behind.
                driver_bind_framebuffer(framebuffer_target, 0);
                return 1;
            }
            if (layer == OPENDRIP_HUD_COMBINED) {
                constexpr GLfloat green[]{0, 1, 0, 1};
                driver_clear_buffer(GL_COLOR, 0, green);
            }
            if (layer == OPENDRIP_HUD_ROWS && probe.row_background) {
                const OpenDripHudRow row{3.f, 2.f, 9.f, 7.f, 2.f, 1, 1, 0};
                const OpenDripHudMaskV1 mask{sizeof(mask), 1, 64, 64, &row, 1,
                                            {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
                const double projection[]{2.0 / 64, 0, 0, 0, 0, -2.0 / 64, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
                return opendrip::hud_gl_draw_background(probe.renderer, &mask, projection, 1, 0,
                                                       opendrip::HudBlendEquation::inherit, opendrip::HudScissor::inherit,
                                                       true, nullptr, nullptr, opendrip::HudRaster::window_frame) == OPENDRIP_OK;
            }
            return 1;
        }

        static int32_t query(void* context) {
            return static_cast<int32_t>(static_cast<const Probe*>(context)->scene);
        }
    };

    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> renderer(opendrip_hud_gl_create(),
                                                                           opendrip_hud_gl_destroy);
    require(renderer != nullptr, "could not create a HUD raster-state renderer");
    GlBlurWork work;
    Probe probe{renderer.get()};
    OpenDripHudGlFrameV1 frame{sizeof(frame), 100, 1, 0, &probe, Probe::stage, nullptr, nullptr};
    glViewport(0, 0, 64, 64);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    const auto draw = [&] {
        return opendrip::hud_gl_draw_window_frame(*renderer, frame, work, 64, 64, Probe::query, false);
    };
    const auto original_state = hud_raster_state();
    GLint original_cull_face = 0;
    glGetIntegerv(GL_CULL_FACE_MODE, &original_cull_face);
    require(draw() == OPENDRIP_OK, "could not seed a HUD raster-state frame");

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glEnable(GL_STENCIL_TEST);
    glCullFace(GL_FRONT_AND_BACK);
    glDepthMask(GL_FALSE);
    constexpr HudRasterState incoming{GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE};
    constexpr HudRasterState rows_mask{GL_FALSE, GL_TRUE, GL_TRUE, GL_FALSE};
    constexpr HudRasterState after_rows{GL_FALSE, GL_TRUE, GL_TRUE, GL_TRUE};
    constexpr HudRasterState filter{GL_FALSE, GL_FALSE, GL_TRUE, GL_FALSE};
    constexpr HudRasterState after_filter{GL_FALSE, GL_FALSE, GL_TRUE, GL_TRUE};
    constexpr HudRasterState after_scene{GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE};
    const auto capture = [&] {
        std::vector<HudRasterDraw> draws;
        active_hud_raster_trace = &draws;
        const auto result = draw();
        active_hud_raster_trace = nullptr;
        GLint cull_face = 0;
        glGetIntegerv(GL_CULL_FACE_MODE, &cull_face);
        require(result == OPENDRIP_OK && hud_raster_state() == incoming && cull_face == GL_FRONT_AND_BACK,
                "HUD frame failed or changed the caller's raster state");
        return draws;
    };
    const auto submitted = [](const std::vector<HudRasterDraw>& draws, GLint target) {
        std::vector<HudRasterState> observed;
        for (const auto& draw : draws) {
            if (draw.framebuffer == target) {
                observed.push_back(draw.state);
            }
        }
        return observed;
    };
    const auto target = [&](opendrip::SharedTarget layer) {
        return static_cast<GLint>(work.shared_target(layer).framebuffer);
    };

    constexpr GLfloat black[]{0, 0, 0, 1};
    driver_clear_buffer(GL_COLOR, 0, black);
    require(submitted(capture(), 0) == std::vector<HudRasterState>(2, incoming),
            "cached HUD did not inherit all of the caller's raster tests");
    program_changes = uniform_queries = 0;
    frame.mode = 0;
    frame.effects = 1;
    require(submitted(capture(), 0) == std::vector<HudRasterState>(5, incoming) &&
            program_changes == 2 && uniform_queries == 0,
            "cached HUD presentation should bind and restore once without looking up uniforms");
    frame.mode = 1;
    frame.effects = 0;
    std::array<GLubyte, 4> pixel{};
    glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
    require(pixel == std::array<GLubyte, 4>{0, 0, 0, 255}, "cached HUD color survived front-and-back culling");

    frame.time_ms += 100;
    probe.row_background = true;
    const auto rows = capture();
    require(submitted(rows, target(opendrip::SharedTarget::hud_rows)) == std::vector<HudRasterState>{rows_mask} &&
            submitted(rows, target(opendrip::SharedTarget::hud_combined)) == std::vector<HudRasterState>{rows_mask} &&
            submitted(rows, 0) == std::vector<HudRasterState>(2, after_rows),
            "HUD row tint, merge and presentation did not carry the expected depth state");

    frame.time_ms += 100;
    frame.mode = 0;
    frame.effects = 1;
    probe.row_background = false;
    watched_framebuffer = work.shared_target(opendrip::SharedTarget::hud_blur_source).framebuffer;
    framebuffer_binds = 0;
    program_changes = 0;
    const auto filtered = capture();
    require(program_changes == 4, "ordinary HUD filter rebound the composite program between adjacent layers");
    require(framebuffer_binds == 1, "ordinary HUD filter rebound its target between clear and three blends");
    watched_framebuffer = 0;
    require(submitted(filtered, target(opendrip::SharedTarget::hud_blur_source)) ==
                std::vector<HudRasterState>(3, incoming) &&
            submitted(filtered, target(opendrip::SharedTarget::blur_work)) == std::vector<HudRasterState>(3, filter) &&
            submitted(filtered, target(opendrip::SharedTarget::hud_blur)) == std::vector<HudRasterState>{filter} &&
            submitted(filtered, 0) == std::vector<HudRasterState>(5, after_filter),
            "HUD ordinary filter did not carry stencil or change depth and cull at the filter boundary");

    frame.time_ms += 100;
    frame.effects = 0;
    probe.scene = work.shared_target(opendrip::SharedTarget::hud_combined).texture;
    program_changes = 0;
    const auto scene = capture();
    require(program_changes == 4, "scene HUD filter rebound the composite program between adjacent layers");
    require(submitted(scene, target(opendrip::SharedTarget::hud_scene_source)) == std::vector<HudRasterState>(2, after_rows) &&
            submitted(scene, target(opendrip::SharedTarget::hud_scene_effect)) ==
                std::vector<HudRasterState>{after_rows, filter} &&
            submitted(scene, 0) == std::vector<HudRasterState>(4, after_scene),
            "HUD external scene did not preserve raster tests through copy, mask, filter and presentation");

    // Seed non-default bindings, including a valid program from the preceding
    // composite, and abort after the first text submission.
    using Generate = void (APIENTRY*)(GLsizei, GLuint*);
    using Remove = void (APIENTRY*)(GLsizei, const GLuint*);
    const auto gen_vao = fragment_probe_proc<Generate>("glGenVertexArrays");
    const auto gen_buffer = fragment_probe_proc<Generate>("glGenBuffers");
    const auto bind_vao = fragment_probe_proc<void (APIENTRY*)(GLuint)>("glBindVertexArray");
    const auto bind_buffer = fragment_probe_proc<void (APIENTRY*)(GLenum, GLuint)>("glBindBuffer");
    const auto delete_vao = fragment_probe_proc<Remove>("glDeleteVertexArrays");
    const auto delete_buffer = fragment_probe_proc<Remove>("glDeleteBuffers");
    require(gen_vao && gen_buffer && bind_vao && bind_buffer && delete_vao && delete_buffer && last_nonzero_program,
            "missing window frame binding probe dependencies");
    const auto bindings = [] {
        std::array<GLint, 5> state{};
        glGetIntegerv(0x8b8d, &state[0]); // GL_CURRENT_PROGRAM
        glGetIntegerv(0x85b5, &state[1]); // GL_VERTEX_ARRAY_BINDING
        glGetIntegerv(0x8894, &state[2]); // GL_ARRAY_BUFFER_BINDING
        glGetIntegerv(draw_framebuffer_binding, &state[3]);
        glGetIntegerv(read_framebuffer_binding, &state[4]);
        return state;
    };
    const auto previous = bindings();
    GLuint vao = 0, buffer = 0;
    gen_vao(1, &vao);
    gen_buffer(1, &buffer);
    bind_vao(vao);
    bind_buffer(0x8892, buffer);
    driver_use_program(last_nonzero_program);
    driver_bind_framebuffer(draw_framebuffer_target, work.shared_target(opendrip::SharedTarget::hud_blur).framebuffer);
    driver_bind_framebuffer(read_framebuffer_target, work.shared_target(opendrip::SharedTarget::hud_blur_source).framebuffer);
    const auto seeded = bindings();
    require(vao && buffer && seeded[0] != 0 && seeded[3] != seeded[4], "missing non-default HUD host bindings");
    probe.row_background = true;
    probe.expected_rows = target(opendrip::SharedTarget::hud_rows);
    frame.time_ms += 100;
    frame.draw_text = [](void* context, OpenDripHudLayer layer) {
        if (layer != OPENDRIP_HUD_ROWS) return 1;
        GLint read = 0, write = 0;
        glGetIntegerv(read_framebuffer_binding, &read);
        glGetIntegerv(draw_framebuffer_binding, &write);
        require(read == write && write == static_cast<Probe*>(context)->expected_rows,
                "HUD stage callback left text targeting the wrong framebuffer");
        const auto projection = opendrip::hud_pixel_projection(64, 64);
        auto& renderer = *static_cast<Probe*>(context)->renderer;
        require(opendrip::hud_gl_draw_font_text(renderer, {"A", 4, 4, 12, 0xffffffffU}, projection.data(), 1,
                                                {false, true, 0.01f}), "could not seed an interrupted HUD text pass");
        return 0;
    };
    require(draw() == OPENDRIP_HOST_FAILURE && bindings() == seeded,
            "interrupted HUD frame did not restore the host program, VAO, buffer and split framebuffers");
    probe.expected_rows = 0;
    frame.draw_text = nullptr;
    frame.time_ms += 100;
    require(draw() == OPENDRIP_OK && bindings() == seeded,
            "HUD bindings were stale after the interrupted frame");
    driver_use_program(static_cast<GLuint>(previous[0]));
    driver_bind_framebuffer(draw_framebuffer_target, static_cast<GLuint>(previous[3]));
    driver_bind_framebuffer(read_framebuffer_target, static_cast<GLuint>(previous[4]));
    bind_vao(static_cast<GLuint>(previous[1]));
    bind_buffer(0x8892, static_cast<GLuint>(previous[2]));
    delete_buffer(1, &buffer);
    delete_vao(1, &vao);

    glCullFace(static_cast<GLenum>(original_cull_face));
    (original_state[0] ? glEnable : glDisable)(GL_DEPTH_TEST);
    (original_state[1] ? glEnable : glDisable)(GL_CULL_FACE);
    (original_state[2] ? glEnable : glDisable)(GL_STENCIL_TEST);
    glDepthMask(original_state[3]);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in HUD raster-state replay");
}

void verify_hud_scene_stencil_handoff() {
    using StencilFaces = std::array<std::array<GLint, 7>, 2>;
    static constexpr std::array<GLenum, 2> sides{GL_FRONT, GL_BACK};
    static constexpr std::array<std::array<GLenum, 7>, 2> fields{{
        {GL_STENCIL_FUNC, GL_STENCIL_REF, GL_STENCIL_VALUE_MASK, GL_STENCIL_WRITEMASK,
         GL_STENCIL_FAIL, GL_STENCIL_PASS_DEPTH_FAIL, GL_STENCIL_PASS_DEPTH_PASS},
        {0x8800, 0x8ca3, 0x8ca4, 0x8ca5, 0x8801, 0x8802, 0x8803},
    }};
    const auto bind = fragment_probe_proc<void (APIENTRY*)(GLenum, GLuint)>("glBindFramebuffer");
    const auto function = fragment_probe_proc<void (APIENTRY*)(GLenum, GLenum, GLint, GLuint)>("glStencilFuncSeparate");
    const auto mask = fragment_probe_proc<void (APIENTRY*)(GLenum, GLuint)>("glStencilMaskSeparate");
    const auto operation = fragment_probe_proc<void (APIENTRY*)(GLenum, GLenum, GLenum, GLenum)>("glStencilOpSeparate");
    require(bind && function && mask && operation, "missing HUD stencil probe entry points");
    const auto observe = [] {
        StencilFaces result{};
        for (std::size_t side = 0; side < sides.size(); ++side) {
            for (std::size_t index = 0; index < fields[side].size(); ++index) {
                glGetIntegerv(fields[side][index], &result[side][index]);
            }
        }
        return result;
    };
    const auto set = [&](const StencilFaces& state) {
        for (std::size_t side = 0; side < sides.size(); ++side) {
            const auto [compare, ref, value_mask, write_mask, fail, depth_fail, pass] = state[side];
            function(sides[side], compare, ref, value_mask);
            mask(sides[side], write_mask);
            operation(sides[side], fail, depth_fail, pass);
        }
    };

    struct Probe {
        GLint texture = 0;
        int queries = 0;
        static int32_t query(void* context) {
            auto& probe = *static_cast<Probe*>(context);
            ++probe.queries;
            return probe.texture;
        }
    } probe;
    const opendrip::HudRasterCache cache{nullptr, nullptr, [](void*, const opendrip::WorldRasterScope&) {}};
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> renderer(opendrip_hud_gl_create(),
                                                                           opendrip_hud_gl_destroy);
    GlBlurWork work;
    require(renderer && work.access_shared_targets({64, 64}) == opendrip::SharedTargetAccess::rebuilt,
            "could not prepare HUD stencil targets");
    OpenDripHudGlFrameV1 frame{sizeof(frame), 100, 0, 0, &probe, [](void*, OpenDripHudLayer) { return 1; },
                              nullptr, nullptr};
    const auto& effect = work.shared_target(opendrip::SharedTarget::hud_scene_effect);
    const auto source = static_cast<GLint>(work.shared_target(opendrip::SharedTarget::hud_combined).texture);
    GLint read = 0;
    glGetIntegerv(read_framebuffer_binding, &read);
    const auto draw = framebuffer();
    bind(framebuffer_target, effect.framebuffer);
    const auto original = observe();
    const auto original_enabled = glIsEnabled(GL_STENCIL_TEST);
    GLint original_clear = 0, original_cull = 0;
    glGetIntegerv(GL_STENCIL_CLEAR_VALUE, &original_clear);
    glGetIntegerv(GL_CULL_FACE_MODE, &original_cull);
    const auto original_cull_enabled = glIsEnabled(GL_CULL_FACE);
    const auto original_scissor = glIsEnabled(GL_SCISSOR_TEST);
    const auto original_viewport = rectangle(GL_VIEWPORT);
    glViewport(0, 0, 64, 64);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT_AND_BACK);
    glStencilMask(0xff);
    glClearStencil(0x80);
    glClear(GL_STENCIL_BUFFER_BIT);
    glClearStencil(0x5a);

    constexpr StencilFaces incoming{{
        {GL_LESS, 0x21, 0x6f, 0x3c, GL_KEEP, GL_INCR, GL_REPLACE},
        {GL_GEQUAL, 0x74, 0x93, 0x5a, GL_ZERO, GL_DECR, GL_INVERT},
    }};
    constexpr std::array<GLint, 7> cleaned{GL_ALWAYS, 0, 0xff, 0xff, GL_KEEP, GL_KEEP, GL_KEEP};
    const auto submit = [&](int width, int height, auto query) {
        opendrip::WorldRasterScope raster{std::nullopt, std::nullopt, false};
        return opendrip::hud_gl_draw_window_frame(*renderer, frame, work, width, height, query, false,
                                                   nullptr, nullptr, &cache);
    };
    set(incoming);
    glEnable(GL_STENCIL_TEST);
    probe.texture = source;
    require(submit(64, 64, Probe::query) == OPENDRIP_OK && probe.queries == 1, "HUD missed a positive scene source");
    require(!glIsEnabled(GL_STENCIL_TEST) && observe() == StencilFaces{cleaned, cleaned},
            "window scene did not leave both stencil faces in their terminal state");
    std::array<GLubyte, 4> value{};
    glReadPixels(16, 16, 1, 1, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, value.data());
    require(value[0] == 0x98, "HUD scene stencil clear did not inherit the front write mask");

    set(incoming);
    glEnable(GL_STENCIL_TEST);
    require(submit(64, 64, Probe::query) == OPENDRIP_OK && probe.queries == 1 &&
                glIsEnabled(GL_STENCIL_TEST) && observe() == incoming,
            "warm HUD scene modified stencil state or queried the source");
    frame.time_ms += 100;
    for (const GLint unavailable : {0, -1}) {
        probe.texture = unavailable;
        require(submit(64, 64, Probe::query) == OPENDRIP_OK && glIsEnabled(GL_STENCIL_TEST) && observe() == incoming,
                "a nonpositive scene source modified stencil state");
        frame.time_ms += 100;
    }
    require(submit(64, 64, nullptr) == OPENDRIP_OK && probe.queries == 3 && glIsEnabled(GL_STENCIL_TEST) &&
                observe() == incoming, "an absent scene source modified stencil state");
    frame.time_ms += 100;
    probe.texture = source;
    require(submit(4, 64, Probe::query) == OPENDRIP_OK && probe.queries == 3 && glIsEnabled(GL_STENCIL_TEST) &&
                observe() == incoming, "the small HUD frame modified stencil state or queried the source");

    const auto verify_positive_name = [&](GLuint name, GLenum expected_error) {
        const auto previous_queries = probe.queries;
        probe.texture = static_cast<GLint>(name);
        frame.time_ms += 100;
        glViewport(7, 9, 32, 24);
        set(incoming);
        glEnable(GL_STENCIL_TEST);
        require(glGetError() == GL_NO_ERROR, "could not seed the scene texture test");
        std::vector<HudRasterDraw> draws;
        SceneBindTrace binding{name};
        active_hud_raster_trace = &draws;
        active_scene_bind = &binding;
        const auto result = submit(64, 64, Probe::query);
        active_scene_bind = nullptr;
        active_hud_raster_trace = nullptr;
        const auto observed_error = glGetError();
        require(result == OPENDRIP_OK && probe.queries == previous_queries + 1 && observed_error == expected_error,
                "window HUD did not preserve the outcome of binding the positive name");
        const auto scene_source = static_cast<GLint>(work.shared_target(opendrip::SharedTarget::hud_scene_source).framebuffer);
        const auto copy = std::find_if(draws.begin(), draws.end(), [scene_source](const HudRasterDraw& entry) {
            return entry.framebuffer == scene_source;
        });
        require(binding.attempts == 1 && binding.blend_enabled && copy != draws.end() && !copy->blend.enabled,
                "window HUD did not bind the scene source before switching the copy blend state");
        const auto count_draws = [&](opendrip::SharedTarget layer) {
            const auto target = static_cast<GLint>(work.shared_target(layer).framebuffer);
            return std::count_if(draws.begin(), draws.end(), [target](const HudRasterDraw& entry) {
                return entry.framebuffer == target;
            });
        };
        require(count_draws(opendrip::SharedTarget::hud_scene_source) == 2 &&
                    count_draws(opendrip::SharedTarget::blur_work) == 3 &&
                    count_draws(opendrip::SharedTarget::hud_scene_effect) == 2,
                "window HUD stopped the scene copy, stencil mask or filter after the bind");
        require(!glIsEnabled(GL_STENCIL_TEST) && observe() == StencilFaces{cleaned, cleaned} &&
                    rectangle(GL_VIEWPORT) == std::array<GLint, 4>{0, 0, 64, 64},
                "positive scene name did not reach the stencil and viewport handoff");
        require(glGetError() == GL_NO_ERROR, "scene replay generated an unexpected additional GL error");
    };

    GLint saved_2d = 0, saved_cube = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &saved_2d);
    glGetIntegerv(0x8514, &saved_cube); // GL_TEXTURE_BINDING_CUBE_MAP
    GLuint cube = 0;
    glGenTextures(1, &cube);
    glBindTexture(0x8513, cube); // GL_TEXTURE_CUBE_MAP
    require(cube && glIsTexture(cube), "could not create a scene name with a different texture target");
    glBindTexture(0x8513, static_cast<GLuint>(saved_cube));
    verify_positive_name(cube, GL_INVALID_OPERATION);
    glDeleteTextures(1, &cube);

    constexpr GLuint unused_name = 0x7fffffff;
    require(!glIsTexture(unused_name), "the unused scene texture name already exists");
    glBindTexture(GL_TEXTURE_2D, unused_name);
    const auto direct_error = glGetError();
    const auto direct_created = glIsTexture(unused_name);
    if (direct_created) {
        glDeleteTextures(1, &unused_name);
    }
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(saved_2d));
    verify_positive_name(unused_name, direct_error);
    require(glIsTexture(unused_name) == direct_created, "scene bind changed the driver's unallocated-name policy");
    if (direct_created) {
        glDeleteTextures(1, &unused_name);
    }

    set(original);
    (original_enabled ? glEnable : glDisable)(GL_STENCIL_TEST);
    glClearStencil(original_clear);
    (original_cull_enabled ? glEnable : glDisable)(GL_CULL_FACE);
    glCullFace(static_cast<GLenum>(original_cull));
    (original_scissor ? glEnable : glDisable)(GL_SCISSOR_TEST);
    glViewport(original_viewport[0], original_viewport[1], original_viewport[2], original_viewport[3]);
    bind(draw_framebuffer_target, static_cast<GLuint>(draw));
    bind(read_framebuffer_target, static_cast<GLuint>(read));
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in HUD scene stencil replay");
}

void verify_hud_viewport_handoff() {
    struct Probe {
        std::array<GLint, 4> viewport{};
        std::array<GLint, 4> combined_viewport{};
        int captures = 0;
        int combined_captures = 0;
        OpenDripHudGl* mask_renderer = nullptr;
        GLuint scene_texture = 0;

        static int32_t query_scene(void* context) {
            return static_cast<int32_t>(static_cast<Probe*>(context)->scene_texture);
        }

        static int stage(void* context, OpenDripHudLayer layer) {
            auto& probe = *static_cast<Probe*>(context);
            if (layer == OPENDRIP_HUD_ELEMENTS) {
                probe.viewport = rectangle(GL_VIEWPORT);
                ++probe.captures;
                if (probe.mask_renderer) {
                    const auto [x, y, width, height] = probe.viewport;
                    const OpenDripHudRow row{3.f, 2.f, 9.f, 7.f, 2.f, 1, 1, 0};
                    const OpenDripHudMaskV1 mask{sizeof(mask), 1, static_cast<float>(width), static_cast<float>(height),
                                                &row, 1, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
                    const double projection[]{2.0 / width, 0, 0, 0, 0, -2.0 / height, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
                    if (opendrip_hud_gl_draw_background(probe.mask_renderer, &mask, projection, 0, 1) != OPENDRIP_OK ||
                        rectangle(GL_VIEWPORT) != std::array<GLint, 4>{x, y, width, height}) {
                        return 0;
                    }
                }
                // Seed the entire layer independently of the callback viewport.
                constexpr GLfloat red[4]{1.f, 0.f, 0.f, 1.f};
                driver_clear_buffer(GL_COLOR, 0, red);
            } else if (layer == OPENDRIP_HUD_COMBINED) {
                probe.combined_viewport = rectangle(GL_VIEWPORT);
                ++probe.combined_captures;
            }
            return 1;
        }
    } probe;

    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(opendrip_hud_gl_create(),
                                                                      opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create a HUD renderer for the viewport test");
    GlBlurWork work;
    OpenDripHudGlFrameV1 frame{sizeof(frame), 1000, 1, 0, &probe, Probe::stage, nullptr, nullptr};
    glDisable(GL_SCISSOR_TEST);
    glDisable(rasterizer_discard);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);

    constexpr std::array<int, 2> physical{56, 42};
    constexpr std::array<int, 2> resized{58, 46};
    constexpr std::array<GLint, 4> incoming{12, 10, 24, 20};
    constexpr std::array<GLint, 4> empty_viewport{12, 10, 0, 20};
    constexpr std::array<std::array<GLint, 2>, 4> pixels{{{20, 18}, {4, 4}, {55, 39}, {57, 44}}};
    const auto draw = [&](const std::array<int, 2>& size, const std::array<GLint, 4>& host,
                          const std::array<GLint, 4>& expected_capture, bool standalone = false, GLuint scene_texture = 0) {
        glViewport(host[0], host[1], host[2], host[3]);
        constexpr GLfloat transparent[4]{};
        driver_clear_buffer(GL_COLOR, 0, transparent);
        probe = {};
        probe.scene_texture = scene_texture;
        const bool ordinary_filter = frame.mode == 0 && frame.effects;
        const auto query = scene_texture ? Probe::query_scene : nullptr;
        const auto submit = [&] {
            return standalone ? opendrip_hud_gl_draw_frame(hud.get(), &frame)
                              : opendrip::hud_gl_draw_window_frame(*hud, frame, work, size[0], size[1], query, false);
        };
        if (ordinary_filter) {
            probe.mask_renderer = hud.get();
            const auto trace = trace_clears(submit);
            require(trace.count <= trace.events.size(), "HUD filter clear trace overflowed");
            const auto mask = static_cast<GLint>(work.shared_target(opendrip::SharedTarget::hud_mask).framebuffer);
            int mask_clears = 0;
            for (std::size_t index = 0; index < trace.count; ++index) {
                const auto& event = trace.events[index];
                if (event.framebuffer == mask && event.attachment == GL_COLOR) {
                    require(event.viewport == expected_capture, "HUD mask changed the warm viewport");
                    ++mask_clears;
                }
            }
            require(mask_clears == 1, "HUD background missed the shared mask target");
        } else {
            require(submit() == OPENDRIP_OK, "HUD viewport frame submission failed");
        }
        const std::array<GLint, 4> physical_viewport{0, 0, size[0], size[1]};
        const auto& expected_combined = ordinary_filter ? physical_viewport : expected_capture;
        require(probe.captures == 1 && probe.viewport == expected_capture,
                "HUD elements captured with the wrong viewport");
        require(probe.combined_captures == 1 && probe.combined_viewport == expected_combined,
                "HUD combined layer captured with the wrong viewport");
        const auto& output = standalone ? host : scene_texture ? physical_viewport : expected_combined;
        require(rectangle(GL_VIEWPORT) == output, "HUD returned the wrong viewport after presentation");
        for (const auto& [x, y] : pixels) {
            std::array<GLubyte, 4> color{};
            glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, color.data());
            const bool inside = x >= output[0] && x < output[0] + output[2] &&
                                y >= output[1] && y < output[1] + output[3];
            const bool correct_red = inside ? color[0] >= (ordinary_filter || scene_texture ? 128 : 255) : color[0] == 0;
            if (!correct_red || color[1] != 0 || color[2] != 0) {
                std::cerr << "HUD frame " << frame.time_ms << " pixel (" << x << ", " << y << ") was "
                          << static_cast<int>(color[0]) << ", " << static_cast<int>(color[1]) << ", "
                          << static_cast<int>(color[2]) << "; expected " << (inside ? "red" : "black") << '\n';
            }
            require(correct_red && color[1] == 0 && color[2] == 0,
                    "HUD presentation rasterized in the wrong viewport");
        }
        frame.time_ms += 1000;
    };

    draw(physical, incoming, {0, 0, physical[0], physical[1]});
    draw(physical, incoming, incoming);
    draw(physical, empty_viewport, empty_viewport);
    draw(resized, incoming, {0, 0, resized[0], resized[1]});
    draw(resized, incoming, incoming);
    draw(resized, incoming, {0, 0, incoming[2] / 2, incoming[3] / 2}, true);
    frame.mode = 0;
    frame.effects = 1;
    draw(resized, incoming, incoming);
    frame.effects = 0;
    draw(resized, incoming, incoming, false, work.shared_target(opendrip::SharedTarget::hud_rows).texture);

    frame.mode = 1;
    draw(resized, incoming, incoming);
    frame.time_ms -= 1000;  // Present the cached opaque layers with no fresh captures.
    const auto initial_logic = glIsEnabled(GL_COLOR_LOGIC_OP);
    GLint initial_logic_mode = 0;
    glGetIntegerv(GL_LOGIC_OP_MODE, &initial_logic_mode);
    glEnable(GL_COLOR_LOGIC_OP);
    glLogicOp(GL_CLEAR);
    for (bool standalone : {false, true}) {
        constexpr GLfloat black[4]{};
        driver_clear_buffer(GL_COLOR, 0, black);
        probe = {};
        const auto status = standalone ? opendrip_hud_gl_draw_frame(hud.get(), &frame)
                                       : opendrip::hud_gl_draw_window_frame(*hud, frame, work, resized[0], resized[1],
                                                                            nullptr, false);
        require(status == OPENDRIP_OK && !probe.captures && !probe.combined_captures,
                "HUD logic probe did not present cached layers");
        GLint logic_mode = 0;
        glGetIntegerv(GL_LOGIC_OP_MODE, &logic_mode);
        require(glIsEnabled(GL_COLOR_LOGIC_OP) && logic_mode == GL_CLEAR && rectangle(GL_VIEWPORT) == incoming,
                "HUD presentation changed the host logic operation or viewport");
        std::array<GLubyte, 4> color{};
        glReadPixels(20, 18, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, color.data());
        require(color[0] == (standalone ? 255 : 0) && color[1] == 0 && color[2] == 0,
                "HUD presentation used the wrong logic-operation policy");
    }
    glLogicOp(static_cast<GLenum>(initial_logic_mode));
    (initial_logic ? glEnable : glDisable)(GL_COLOR_LOGIC_OP);

    const auto bind = fragment_probe_proc<void (APIENTRY*)(GLenum, GLuint)>("glBindFramebuffer");
    require(bind != nullptr, "missing framebuffer entry for the viewport handoff");
    const auto host_draw = work.shared_target(opendrip::SharedTarget::hud_rows).framebuffer;
    const auto host_read = work.shared_target(opendrip::SharedTarget::hud_scene_effect).framebuffer;
    bind(draw_framebuffer_target, host_draw);
    bind(read_framebuffer_target, host_read);
    const auto verify_split_bindings = [&] {
        GLint read = 0;
        glGetIntegerv(read_framebuffer_binding, &read);
        require(framebuffer() == static_cast<GLint>(host_draw) && read == static_cast<GLint>(host_read),
                "HUD did not restore separate host framebuffer bindings");
    };
    frame.effects = 1;
    frame.mode = 0;
    frame.time_ms += 1000;
    probe = {};
    require(opendrip::hud_gl_draw_window_frame(*hud, frame, work, resized[0], resized[1], nullptr, false) == OPENDRIP_OK &&
                rectangle(GL_VIEWPORT) == std::array<GLint, 4>{0, 0, resized[0], resized[1]},
            "filter viewport did not survive restoration of the split framebuffer bindings");
    verify_split_bindings();
    glViewport(incoming[0], incoming[1], incoming[2], incoming[3]);
    frame.time_ms += 1000;
    frame.draw_stage = [](void*, OpenDripHudLayer) {
        glViewport(0, 0, 1, 1);
        return 0;
    };
    require(opendrip::hud_gl_draw_window_frame(*hud, frame, work, resized[0], resized[1], nullptr, false) ==
                OPENDRIP_HOST_FAILURE && rectangle(GL_VIEWPORT) == incoming,
            "failed window stage did not restore the host viewport");
    verify_split_bindings();
    require(opendrip::hud_gl_draw_window_frame(*hud, frame, work, 4, resized[1], nullptr, false) == OPENDRIP_OK &&
                rectangle(GL_VIEWPORT) == incoming, "small window frame changed the host viewport");
    verify_split_bindings();
    bind(framebuffer_target, 0);
    require(work.stop(), "could not release the HUD viewport test targets");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the HUD viewport test");
}

void verify_hud_sampler_handoff() {
    constexpr GLenum texture0 = 0x84c0;
    constexpr GLenum active_texture = 0x84e0;
    constexpr GLenum sampler_binding = 0x8919;
    constexpr GLint clamp_to_border = 0x812d;
    constexpr GLuint hud_unit = 4;
    const auto proc = [](const char* name) { return reinterpret_cast<void*>(wglGetProcAddress(name)); };
    const auto active = reinterpret_cast<void (APIENTRY*)(GLenum)>(proc("glActiveTexture"));
    const auto generate = reinterpret_cast<void (APIENTRY*)(GLsizei, GLuint*)>(proc("glGenSamplers"));
    const auto remove = reinterpret_cast<void (APIENTRY*)(GLsizei, const GLuint*)>(proc("glDeleteSamplers"));
    const auto bind = reinterpret_cast<void (APIENTRY*)(GLuint, GLuint)>(proc("glBindSampler"));
    const auto parameter = reinterpret_cast<void (APIENTRY*)(GLuint, GLenum, GLint)>(proc("glSamplerParameteri"));
    const auto border_color = reinterpret_cast<void (APIENTRY*)(GLuint, GLenum, const GLfloat*)>(
        proc("glSamplerParameterfv"));
    const auto bind_framebuffer = reinterpret_cast<void (APIENTRY*)(GLenum, GLuint)>(proc("glBindFramebuffer"));
    constexpr GLenum texture_border_color = 0x1004;

    struct MaskProbe {
        OpenDripHudGl* renderer;
        GLubyte alpha = 0;
        bool overlap = false;
        GLint texture_after_mask = 0;

        static int stage(void* context, OpenDripHudLayer layer) {
            if (layer != OPENDRIP_HUD_ROWS) {
                return 1;
            }
            auto& probe = *static_cast<MaskProbe*>(context);
            constexpr OpenDripHudRow row{2, 2, 1, 1, 0, 1, 1, 0};
            const OpenDripHudMaskV1 mask{sizeof(mask), 1, 32, 32, &row, 1,
                                         {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
            constexpr double projection[]{0.0625, 0, 0, 0, 0, -0.0625, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
            opendrip::RectangleBatch overlay;
            if (probe.overlap) {
                overlay.add(row, 32, 32, {0, 0, 0, 0.5f});
            }
            if (opendrip::hud_gl_draw_background(probe.renderer, &mask, projection, 1, 0,
                                                 opendrip::HudBlendEquation::inherit,
                                                 opendrip::HudScissor::inherit, false,
                                                 probe.overlap ? &overlay : nullptr) != OPENDRIP_OK) {
                return 0;
            }
            std::array<GLubyte, 4> pixel{};
            glReadPixels(1, 14, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
            probe.alpha = pixel[3];
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &probe.texture_after_mask);
            return 1;
        }
    };
    const auto read_red = [](GLint x, GLint y) {
        std::array<GLubyte, 4> pixel{};
        glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
        return pixel[0];
    };
    GlBlurWork work;
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(opendrip_hud_gl_create(),
                                                                      opendrip_hud_gl_destroy);
    require(hud && work.access_shared_targets({64, 64}) == opendrip::SharedTargetAccess::rebuilt,
            "could not prepare the HUD sampler probe");
    GLuint sampler = 0;
    generate(1, &sampler);
    parameter(sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    parameter(sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    parameter(sampler, GL_TEXTURE_WRAP_S, clamp_to_border);
    parameter(sampler, GL_TEXTURE_WRAP_T, clamp_to_border);
    constexpr std::array<GLfloat, 4> red{1, 0, 0, 1};
    border_color(sampler, texture_border_color, red.data());
    active(texture0 + 1);

    const auto expect_binding = [&](GLuint expected) {
        GLint observed = 0;
        glGetIntegerv(active_texture, &observed);
        require(observed == texture0 + 1, "HUD changed the host active texture unit");
        active(texture0 + hud_unit);
        glGetIntegerv(sampler_binding, &observed);
        active(texture0 + 1);
        require(observed == static_cast<GLint>(expected), "HUD changed the host sampler binding");
    };
    MaskProbe probe{hud.get()};
    OpenDripHudGlFrameV1 frame{sizeof(frame), 1000, 1, 0, &probe, MaskProbe::stage, nullptr, nullptr};
    for (const auto binding : {0U, sampler}) {
        bind(hud_unit, binding);
        glViewport(0, 0, 32, 32);
        require(opendrip::hud_gl_draw_window_frame(*hud, frame, work, 64, 64, nullptr, false) == OPENDRIP_OK,
                "could not draw the window HUD mask with a host sampler");
        // The 32x32 viewport samples four adjacent texels of the full-size mask
        // at this pixel. Only one of the four contains a mask value of one.
        require(binding ? probe.alpha >= 46 && probe.alpha <= 49 : probe.alpha == 0,
                "window HUD mask used the wrong filtering at a subviewport pixel");
        expect_binding(binding);
        frame.time_ms += 1000;
    }

    const auto mask_red = [&] {
        GLint previous = 0;
        glGetIntegerv(read_framebuffer_binding, &previous);
        bind_framebuffer(read_framebuffer_target, work.shared_target(opendrip::SharedTarget::hud_mask).framebuffer);
        const auto red = read_red(2, 29);
        bind_framebuffer(read_framebuffer_target, static_cast<GLuint>(previous));
        return red;
    };
    require(mask_red() == 255, "HUD mask row did not cover the overlap probe texel");
    probe.overlap = true;
    require(opendrip::hud_gl_draw_window_frame(*hud, frame, work, 64, 64, nullptr, false) == OPENDRIP_OK,
            "could not draw a mask overlay");
    const auto overlap_red = mask_red();
    require(overlap_red == 127 || overlap_red == 128, "HUD mask overlay missed source-over blend factors");
    expect_binding(sampler);
    frame.time_ms += 1000;

    frame.mode = 0;
    frame.effects = 1;
    frame.draw_stage = [](void*, OpenDripHudLayer) { return 1; };
    for (const auto binding : {0U, sampler}) {
        bind(hud_unit, binding);
        glViewport(0, 0, 64, 64);
        require(opendrip::hud_gl_draw_window_frame(*hud, frame, work, 64, 64, nullptr, false) == OPENDRIP_OK,
                "could not draw the window HUD filter with a host sampler");
        bind_framebuffer(read_framebuffer_target, work.shared_target(opendrip::SharedTarget::hud_blur).framebuffer);
        require(binding ? read_red(0, 0) > 0 : read_red(0, 0) == 0,
                "window HUD filter did not use the host sampler border");
        require(read_red(32, 32) == 0, "window HUD sampler changed the interior of the transparent filter");
        bind_framebuffer(read_framebuffer_target, 0);
        expect_binding(binding);
        frame.time_ms += 1000;
    }

    constexpr GLfloat transparent[4]{};
    driver_clear_buffer(GL_COLOR, 0, transparent);
    const auto texture = work.shared_target(opendrip::SharedTarget::hud_elements).texture;
    require(opendrip_hud_gl_draw_blur(hud.get(), texture, 2, 1.33f) == OPENDRIP_OK && read_red(0, 0) == 0,
            "standalone HUD filter used the host sampler border");
    expect_binding(sampler);

    struct TextureHandoff {
        opendrip::WorldTextureState state;
        int writes = 0;
    } handoff;
    handoff.state.active_unit = 1;
    handoff.state.names[2] = 17;
    handoff.state.names[3] = 21;
    const opendrip::GlTextureCache cache{
        &handoff,
        [](void* context) { return static_cast<TextureHandoff*>(context)->state; },
        [](void* context, const opendrip::WorldTextureState& state) {
            auto& result = *static_cast<TextureHandoff*>(context);
            result.state = state;
            ++result.writes;
        },
    };
    for (const bool same_source : {false, true}) {
        opendrip::WorldRasterScope texture_scope(std::nullopt, std::nullopt);
        active_texture_queries = 0;
        opendrip::hud_gl_begin_textures(same_source ? hud.get() : nullptr, texture_scope, cache.read(cache.context),
                                        false);
        require(texture_scope.textures() && active_texture_queries == (same_source ? 0u : 1u),
                "HUD did not reuse the current context's texture selector after renderer creation");
        const auto mask = work.shared_target(opendrip::SharedTarget::hud_mask).texture;
        const auto rows = work.shared_target(opendrip::SharedTarget::hud_rows).texture;
        if (same_source) {
            texture_scope.bind_source_texture(static_cast<int>(rows));
            texture_scope.bind_source_texture(static_cast<int>(mask));
        }
        frame.mode = 1;
        frame.effects = 0;
        frame.draw_stage = MaskProbe::stage;
        require(opendrip::hud_gl_draw_window_frame(*hud, frame, work, 64, 64, nullptr, false, nullptr, &cache) ==
                    OPENDRIP_OK && handoff.writes == 1 + same_source && handoff.state.active_unit == 0 &&
                    handoff.state.names[2] == 17 && handoff.state.names[3] == 21,
                "window HUD failed to publish the texture cache");
        require(probe.texture_after_mask == static_cast<GLint>(same_source ? rows : mask),
                "HUD mask did not restore from the previous logical source slot");
        GLint observed = -1;
        glGetIntegerv(active_texture, &observed);
        require(observed == texture0, "window HUD did not finish on texture unit zero");
        active(texture0 + hud_unit);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &observed);
        require(observed == 0, "window HUD failed to unbind its source unit");
        glGetIntegerv(sampler_binding, &observed);
        require(observed == static_cast<GLint>(sampler), "window HUD did not preserve the sampler");
        frame.time_ms += 1000;
    }
    bind(hud_unit, 0);
    active(texture0);
    remove(1, &sampler);
    require(work.stop(), "could not release the HUD sampler probe targets");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the HUD sampler probe");
}

void verify_hud_rounded_list_edge() {
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(opendrip_hud_gl_create(),
                                                                       opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create the rounded list edge renderer");
    const auto projection = opendrip::hud_pixel_projection(32.0f, 32.0f);
    constexpr std::array<double, 16> model{0.5, 0, 0, 0, 0, 10, 0, 0, 0, 0, 0, 0, 31.5, 0, 0, 1};
    const auto read_pixel = [](int x, int y) {
        std::array<GLubyte, 4> color{};
        glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, color.data());
        return color;
    };
    constexpr std::array<GLubyte, 4> clear{};
    glViewport(0, 0, 64, 64);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDisable(GL_BLEND);
    for (const bool clipped : {false, true}) {
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        if (clipped) {
            glEnable(GL_SCISSOR_TEST);
            glScissor(63, 48, 1, 12);
        }
        const OpenDripHudColor accent = clipped ? OpenDripHudColor{0.95f, 0.85f, 0.8f, 1.0f}
                                                : OpenDripHudColor{0.2f, 0.45f, 0.7f, 1.0f};
        const float fade = clipped ? 0.1f : 1.0f;
        const float phase = clipped ? 5.25f : 1.5f;
        const float line_height = clipped ? 116.25f : 193.75f;
        require(opendrip::hud_gl_draw_rounded_list_edge(*hud, projection.data(), model.data(), accent,
                                                       fade, line_height, phase),
                "could not submit the rounded list strip");
        for (const int y : {49, 58}) {
            const auto color = read_pixel(63, y);
            const float radians = (y + 0.5f) * 150.0f / line_height * 0.025f + phase;
            const float weight = 0.3f * (1.0f - std::sin(radians));
            const auto matches = [&](int channel, float value) {
                const auto expected = std::lround((value + (fade - value) * weight) * 255.0f);
                return std::abs(expected - color[channel]) <= 1;
            };
            require(matches(0, accent.red) && matches(1, accent.green) && matches(2, accent.blue) && color[3] == 255,
                    "rounded list strip pixel did not match the sweep calculation");
        }
        require((read_pixel(62, 49) == clear) == clipped && read_pixel(61, 49) == clear &&
                    read_pixel(63, 43) == clear && (read_pixel(63, 61) == clear) == clipped,
                "rounded list strip did not retain its width, height or clipping");
        GLint src = 0, dst = 0;
        glGetIntegerv(0x80c9, &src);
        glGetIntegerv(0x80c8, &dst);
        require(!glIsEnabled(GL_BLEND) && src == GL_SRC_ALPHA && dst == GL_ONE &&
                    static_cast<bool>(glIsEnabled(GL_SCISSOR_TEST)) == clipped,
                "rounded list strip changed the host blend or scissor state");
    }
    glDisable(GL_SCISSOR_TEST);

    struct WindowProbe {
        OpenDripHudGl& hud;
        const double* projection;
        const double* model;

        static int draw_stage(void* context, OpenDripHudLayer layer) {
            if (layer != OPENDRIP_HUD_ROWS) {
                return 1;
            }
            const auto& probe = *static_cast<const WindowProbe*>(context);
            const OpenDripHudRow row{3.f, 2.f, 9.f, 7.f, 2.f, 1, 1, 0};
            const OpenDripHudMaskV1 mask{sizeof(mask), 1, 32, 32, &row, 1,
                                        {0.5, 0, 0, 0, 0, 0.5, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
            return opendrip::hud_gl_draw_background(&probe.hud, &mask, probe.projection, 1, 0,
                                                    opendrip::HudBlendEquation::inherit, opendrip::HudScissor::inherit,
                                                    true, nullptr, nullptr,
                                                    opendrip::HudRaster::window_frame) == OPENDRIP_OK;
        }

        static int draw_text(void* context, OpenDripHudLayer layer) {
            const auto& probe = *static_cast<const WindowProbe*>(context);
            return layer != OPENDRIP_HUD_ROWS ||
                   opendrip::hud_gl_draw_rounded_list_edge(probe.hud, probe.projection, probe.model,
                                                           {0.2f, 0.45f, 0.7f, 1.0f}, 1.0f, 193.75f, 1.5f);
        }
    };

    GlBlurWork work;
    WindowProbe probe{*hud, projection.data(), model.data()};
    OpenDripHudGlFrameV1 frame{sizeof(frame), 100, 1, 0, &probe, WindowProbe::draw_stage, WindowProbe::draw_text, nullptr};
    const auto original_state = hud_raster_state();
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    for (const auto cull : {GL_FALSE, GL_TRUE}) {
        (cull ? glEnable : glDisable)(GL_CULL_FACE);
        for (const auto stencil : {GL_FALSE, GL_TRUE}) {
            (stencil ? glEnable : glDisable)(GL_STENCIL_TEST);
            const auto incoming = hud_raster_state();
            std::vector<HudRasterDraw> draws;
            active_hud_raster_trace = &draws;
            const int result = opendrip::hud_gl_draw_window_frame(*hud, frame, work, 64, 64, nullptr, false);
            active_hud_raster_trace = nullptr;
            const auto rows = static_cast<GLint>(work.shared_target(opendrip::SharedTarget::hud_rows).framebuffer);
            const HudRasterState expected{GL_FALSE, incoming[1], incoming[2], GL_FALSE};
            std::vector<HudRasterState> row_draws;
            for (const auto& draw : draws) {
                if (draw.framebuffer == rows && draw.primitive == GL_TRIANGLE_STRIP && draw.count == 4) {
                    row_draws.push_back(draw.state);
                }
            }
            require(result == OPENDRIP_OK && row_draws == std::vector<HudRasterState>(2, expected) &&
                        hud_raster_state() == incoming,
                    "rounded list strip did not inherit the window row raster state");
            frame.time_ms += 100;
        }
    }
    (original_state[0] ? glEnable : glDisable)(GL_DEPTH_TEST);
    (original_state[1] ? glEnable : glDisable)(GL_CULL_FACE);
    (original_state[2] ? glEnable : glDisable)(GL_STENCIL_TEST);
    glDepthMask(original_state[3]);
    require(work.stop(), "could not release the rounded list strip frame targets");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the rounded list strip probe");
}

void verify_hud_font_atlas_first_use() {
    constexpr GLenum unpack_buffer = 0x88ec;
    constexpr GLenum unpack_buffer_binding = 0x88ef;
    constexpr std::array<GLenum, 3> host_units{texture0 + 2, texture0 + 4, texture0 + 5};
    constexpr std::array<GLenum, 4> unpack_states{
        GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_PIXELS, GL_UNPACK_SKIP_ROWS,
    };
    constexpr std::array<GLint, 4> host_unpack{8, 19, 2, 3};
    constexpr double projection[]{0.0625, 0, 0, 0, 0, -0.0625, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
    constexpr opendrip::HudFontStyle style{true, false, 0.0f};
    const auto proc = [](const char* name) { return reinterpret_cast<void*>(wglGetProcAddress(name)); };
    const auto active = reinterpret_cast<void (APIENTRY*)(GLenum)>(proc("glActiveTexture"));
    const auto generate = reinterpret_cast<void (APIENTRY*)(GLsizei, GLuint*)>(proc("glGenBuffers"));
    const auto bind = reinterpret_cast<void (APIENTRY*)(GLenum, GLuint)>(proc("glBindBuffer"));
    const auto remove = reinterpret_cast<void (APIENTRY*)(GLsizei, const GLuint*)>(proc("glDeleteBuffers"));
    const auto value = [](GLenum state) {
        GLint result = 0;
        glGetIntegerv(state, &result);
        return result;
    };
    std::array<GLuint, host_units.size()> textures{};
    glGenTextures(static_cast<GLsizei>(textures.size()), textures.data());
    for (std::size_t index = 0; index < textures.size(); ++index) {
        active(host_units[index]);
        glBindTexture(GL_TEXTURE_2D, textures[index]);
    }
    active(host_units.front());
    GLuint buffer = 0;
    generate(1, &buffer);
    bind(unpack_buffer, buffer);
    for (std::size_t index = 0; index < unpack_states.size(); ++index) {
        glPixelStorei(unpack_states[index], host_unpack[index]);
    }

    const auto verify = [&](auto draw, bool expect_upload) {
        std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(
            opendrip_hud_gl_create(), opendrip_hud_gl_destroy);
        require(hud != nullptr, "could not create the HUD font atlas probe");
        std::vector<AtlasUpload> uploads;
        atlas_uploads = &uploads;
        const bool cold = draw(*hud);
        const bool warm = draw(*hud);
        atlas_uploads = nullptr;
        require(cold && warm, "HUD font atlas probe failed to draw");
        require(uploads.size() == (expect_upload ? 1u : 0u), "HUD font atlas first-use upload count differs");
        require(value(active_texture) == static_cast<GLint>(host_units.front()),
                "HUD font atlas changed the active texture unit");
        require(value(unpack_buffer_binding) == static_cast<GLint>(buffer), "HUD font atlas changed the unpack buffer");
        for (std::size_t index = 0; index < unpack_states.size(); ++index) {
            require(value(unpack_states[index]) == host_unpack[index], "HUD font atlas changed unpack parameters");
        }
        for (std::size_t index = 0; index < textures.size(); ++index) {
            active(host_units[index]);
            require(value(GL_TEXTURE_BINDING_2D) == static_cast<GLint>(textures[index]),
                    "HUD font atlas changed a host texture binding");
        }
        active(host_units.front());
        if (expect_upload) {
            const auto& upload = uploads.front();
            require(upload.unit == static_cast<GLint>(texture0 + 5) && glIsTexture(upload.texture),
                    "HUD font atlas upload must use unit 5");
            hud.reset();
            require(!glIsTexture(upload.texture), "HUD font atlas survived the renderer's last reference");
        }
    };

    for (auto text : std::array<const char*, 3>{nullptr, "", " "}) {
        verify([&](OpenDripHudGl& hud) {
            return opendrip::hud_gl_draw_font_text(hud, {text, 2, 2, 8, 0xffffffffu}, projection, 1.0f, style);
        }, true);
    }
    verify([&](OpenDripHudGl& hud) {
        return opendrip::hud_gl_draw_font_icons(hud, nullptr, 0, projection, 1.0f, false);
    }, false);
    for (const std::uint8_t glyph : std::array<std::uint8_t, 2>{' ', '#'}) {
        verify([&](OpenDripHudGl& hud) {
            const opendrip::HudFontIcon icon{glyph, 2, 2, 8, 0xffffffffu, true};
            return opendrip::hud_gl_draw_font_icons(hud, &icon, 1, projection, 1.0f, false);
        }, true);
    }
    const GLint major = value(0x821b), minor = value(0x821c);
    if (major > 4 || (major == 4 && minor >= 3)) {
        const std::string oversized(opendrip::hud_text_batch_capacity + 1, ' ');
        for (auto text : std::array<const char*, 3>{nullptr, "", oversized.c_str()}) {
            verify([&](OpenDripHudGl& hud) {
                return opendrip::hud_gl_draw_font_fragments(hud, {{{text, 2, 2, 8, 0xffffffffu}, style}},
                                                            projection, 1.0f, false);
            }, text == oversized.c_str());
        }
    }

    glDeleteTextures(static_cast<GLsizei>(textures.size()), textures.data());
    remove(1, &buffer);
    for (std::size_t index = 0; index < unpack_states.size(); ++index) {
        glPixelStorei(unpack_states[index], index == 0 ? 4 : 0);
    }
    active(texture0);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the HUD font atlas probe");
}

void verify_hud_immediate_text_cache() {
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(
        opendrip_hud_gl_create(), opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create the HUD immediate cache probe");
    glViewport(0, 0, 64, 64);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0);
    const auto projection = opendrip::hud_pixel_projection(32, 32);
    const opendrip::HudFontStyle style{true, false, 0.0f};
    const OpenDripHudText text{"CacheProbe!", 8, 8, 16, 0xffffffffU};
    const auto stats = [&] { return opendrip::hud_gl_immediate_text_cache_stats(*hud); };
    opendrip::hud_gl_reset_immediate_text_cache_stats(*hud);

    require(opendrip::hud_gl_draw_font_text(*hud, text, projection.data(), 1, style),
            "cold immediate text draw failed");
    auto first = stats();
    require(first.misses == 1 && first.hits == 0 && first.uploads == 1 && first.entries == 1,
            "cold immediate text did not create one cache entry");
    require(opendrip::hud_gl_draw_font_text(*hud, text, projection.data(), 1, style),
            "warm immediate text draw failed");
    first = stats();
    require(first.misses == 1 && first.hits == 1 && first.uploads == 1 && first.entries == 1,
            "repeated immediate text did not hit the geometry cache");
    const OpenDripHudText moved{"CacheProbe!", 18, 14, 24, 0xffffffffU};
    require(opendrip::hud_gl_draw_font_text(*hud, moved, projection.data(), 1, style),
            "moved immediate text draw failed");
    first = stats();
    require(first.misses == 1 && first.hits == 2 && first.uploads == 1,
            "immediate text position/size was not supplied by uniforms");
    const OpenDripHudText colored{"CacheProbe!", 8, 8, 16, 0xff40c080U};
    require(opendrip::hud_gl_draw_font_text(*hud, colored, projection.data(), 1, style),
            "colored immediate text draw failed");
    first = stats();
    require(first.misses == 2 && first.uploads == 1 && first.color_uploads == 2 && first.entries == 2,
            "a new immediate color did not share the original position/UV buffer");

    glClear(GL_COLOR_BUFFER_BIT);
    require(opendrip::hud_gl_draw_font_text(*hud, moved, projection.data(), 1, style),
            "cached transformed immediate text draw failed");
    std::array<GLubyte, 64 * 64 * 4> cached_pixels{};
    glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, cached_pixels.data());
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> fresh(
        opendrip_hud_gl_create(), opendrip_hud_gl_destroy);
    require(fresh != nullptr, "could not create the fresh immediate comparison renderer");
    glClear(GL_COLOR_BUFFER_BIT);
    require(opendrip::hud_gl_draw_font_text(*fresh, moved, projection.data(), 1, style),
            "fresh immediate comparison draw failed");
    std::array<GLubyte, 64 * 64 * 4> fresh_pixels{};
    glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, fresh_pixels.data());
    require(cached_pixels == fresh_pixels,
            "cached immediate text transform differed from a fresh geometry build");

    const auto read_text = [&](OpenDripHudGl& renderer, const OpenDripHudText& value) {
        glClear(GL_COLOR_BUFFER_BIT);
        require(opendrip::hud_gl_draw_font_text(renderer, value, projection.data(), 1, style),
                "immediate color comparison failed");
        std::array<GLubyte, 64 * 64 * 4> pixels{};
        glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        return pixels;
    };
    const auto white_pixels = read_text(*hud, text);
    const auto green_pixels = read_text(*hud, colored);
    require(white_pixels != green_pixels && green_pixels == read_text(*fresh, colored) &&
                white_pixels == read_text(*hud, text) && stats().uploads == 1 && stats().color_uploads == 2,
            "switching the cached color buffer corrupted the glyphs or rebuilt the geometry");
    const std::string streamed_label = std::string(text.text) + std::string(2048, ' ');
    const OpenDripHudText streamed_text{streamed_label.c_str(), text.x, text.y, text.size, text.argb};
    require(read_text(*hud, streamed_text) == white_pixels, "indexed and streamed immediate text differ");

    opendrip::hud_gl_reset_immediate_text_cache_stats(*hud);
    const opendrip::HudPanelTextFragment panel{OpenDripHudText{"&aCache", 12, 12, 20, 0xffffffffU}, 0.05f};
    require(opendrip::hud_gl_draw_panel_text(*hud, &panel, 1, projection.data(), 1, true, false) &&
                opendrip::hud_gl_draw_panel_text(*hud, &panel, 1, projection.data(), 1, true, false),
            "panel text draws failed");
    if (!opendrip::hud_gl_uses_batched_text(*hud)) {
        first = stats();
        require(first.misses == 1 && first.hits == 1 && first.uploads == 1,
                "immediate panel text did not reuse its cache entry");
    }
    opendrip::hud_gl_reset_immediate_text_cache_stats(*hud);
    const OpenDripHudText shadowed{"&aCache", 12, 12, 20, 0xffffffffU};
    require(opendrip::hud_gl_draw_font_text(*hud, shadowed, projection.data(), 1, {true, true, 0.05f}) &&
                opendrip::hud_gl_draw_font_text(*hud, shadowed, projection.data(), 1, {true, true, 0.05f}),
            "styled immediate text draws failed");
    first = stats();
    require(first.misses == 1 && first.hits == 1 && first.uploads == 1,
            "styled immediate text did not reuse its cache entry");
    const auto read_style = [&](OpenDripHudGl& renderer, opendrip::HudFontStyle current) {
        glClear(GL_COLOR_BUFFER_BIT);
        require(opendrip::hud_gl_draw_font_text(renderer, shadowed, projection.data(), 1, current),
                "shadow style variant draw failed");
        std::array<GLubyte, 64 * 64 * 4> pixels{};
        glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        return pixels;
    };
    const auto plain = read_style(*hud, {true, false, 0.05f});
    first = stats();
    require(first.misses == 1 && first.hits == 2 && first.uploads == 1,
            "shadow change rebuilt immediate geometry");
    require(plain != read_style(*hud, {true, true, 0.05f}) &&
                plain != read_style(*hud, {false, false, 0.05f}) &&
                plain != read_style(*hud, {true, false, 0.15f}) &&
                plain == read_style(*fresh, {true, false, 0.05f}),
            "cached style change was ignored or differed from a fresh draw");
    require(stats().uploads == 1, "coverage or thickness change rebuilt immediate geometry");

    if (!opendrip::hud_gl_uses_batched_text(*hud)) {
        // More than the former 64-entry limit, simulating three fragments per row.
        std::array<std::string, 96> labels;
        std::vector<opendrip::HudFontTextFragment> fragments;
        for (std::size_t i = 0; i < labels.size(); ++i) {
            labels[i] = "Row-" + std::to_string(i);
            fragments.push_back({{labels[i].c_str(), i + 1 == labels.size() ? 2.0f : 40.0f, 5, 12, 0xff3070a0U},
                                 {true, i % 2 == 0, 0.0f}, 0.5f});
        }
        const auto draw = [&](OpenDripHudGl& renderer, const auto& list) {
            require(opendrip::hud_gl_draw_font_fragments(renderer, list, projection.data(), 1, false),
                    "immediate fragment run failed");
        };
        const auto read_run = [&](OpenDripHudGl& renderer) {
            glClear(GL_COLOR_BUFFER_BIT);
            draw(renderer, fragments);
            std::array<GLubyte, 64 * 64 * 4> pixels{};
            glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            return pixels;
        };
        opendrip::hud_gl_reset_immediate_text_cache_stats(*hud);
        const auto animated = read_run(*hud);
        require(stats().uploads == labels.size(), "cold list did not build one entry per fragment");
        for (auto& fragment : fragments) fragment.wave = 3.0f;
        opendrip::hud_gl_reset_immediate_text_cache_stats(*hud);
        program_changes = uniform_queries = 0;
        const auto advanced = read_run(*hud);
        require(stats().hits == labels.size() && !stats().misses && !stats().uploads && !stats().color_uploads &&
                    program_changes == 2 && !uniform_queries,
                "animated list re-uploaded geometry or rebound the shader for each fragment");
        require(animated != advanced && advanced == read_run(*fresh),
                "cached wave did not advance or differed from a cold draw");
        for (auto& fragment : fragments) {
            fragment.wave = 0;
            fragment.text.size = 14;
            fragment.style = {false, !fragment.style.shadow, 0.08f};
        }
        const auto restyled = read_run(*hud);
        require(restyled != advanced && restyled == read_run(*fresh) && !stats().uploads,
                "restyled list reused stale uniforms or rebuilt geometry");

        // Uncached text and panel icons use vertex styles. Check both transitions
        // against standalone calls, including the return to cached text.
        const std::string streamed = "B" + std::string(2048, ' ');
        const std::vector<opendrip::HudFontTextFragment> mixed{
            {{"A", 1, 2, 12, 0xff80c030U}, {false, true, 0.06f}, 3.0f},
            {{streamed.c_str(), 11, 2, 12, 0xff30c080U}, {true, false, 0.0f}},
            {{"C", 21, 2, 12, 0xff3080c0U}, {true, true, 0.01f}, 1.0f}};
        glClear(GL_COLOR_BUFFER_BIT);
        draw(*hud, mixed);
        glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, cached_pixels.data());
        glClear(GL_COLOR_BUFFER_BIT);
        for (const auto& part : mixed) draw(*fresh, std::vector<opendrip::HudFontTextFragment>{part});
        glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, fresh_pixels.data());
        require(cached_pixels == fresh_pixels, "streamed fragment changed adjacent cached text");
        const opendrip::HudPanelTextFragment parts[]{
            {{"A", 1, 5, 12, 0xff80c030U}, 0.01f},
            {{"C", 21, 5, 12, 0xff3080c0U}, 0.10f, opendrip::HudFontIcon{'!', 11, 5, 12, 0xffffffffU, false}}};
        glClear(GL_COLOR_BUFFER_BIT);
        require(opendrip::hud_gl_draw_panel_text(*hud, parts, 2, projection.data(), 1, true, false),
                "panel fragment run failed");
        glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, cached_pixels.data());
        glClear(GL_COLOR_BUFFER_BIT);
        for (const auto& part : parts) {
            require(opendrip::hud_gl_draw_panel_text(*fresh, &part, 1, projection.data(), 1, true, false),
                    "standalone panel fragment failed");
        }
        glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, fresh_pixels.data());
        require(cached_pixels == fresh_pixels, "inline icon changed adjacent cached panel text");
    }

    const auto count = stats().entries;
    for (int i = 0; i < 99; ++i) opendrip::hud_gl_advance_immediate_text_cache(*hud);
    require(stats().entries == count, "immediate entries expired before 100 maintenance ticks");
    require(opendrip::hud_gl_draw_font_text(*hud, text, projection.data(), 1, style),
            "immediate entry refresh failed");
    opendrip::hud_gl_advance_immediate_text_cache(*hud);
    require(stats().entries == 1, "phase 6 did not retain only the refreshed immediate entry");
    opendrip::hud_gl_reset_immediate_text_cache_stats(*hud);
    require(read_text(*hud, colored) == green_pixels && stats().color_uploads == 1 && !stats().uploads,
            "expiring one color destroyed geometry still used by another color");
    for (int i = 0; i < 99; ++i) opendrip::hud_gl_advance_immediate_text_cache(*hud);
    require(stats().entries == 1, "the two immediate color lifetimes were coupled");
    opendrip::hud_gl_advance_immediate_text_cache(*hud);
    require(!stats().entries, "immediate entry survived 100 ticks without use");
    require(read_text(*hud, text) == white_pixels && stats().uploads == 1,
            "geometry was not rebuilt after the last color expired");
    const auto draw_variant = [&](std::uint32_t index) {
        auto variant = text;
        variant.argb = 0xff000000U | index;
        require(opendrip::hud_gl_draw_font_text(*hud, variant, projection.data(), 1, style),
                "immediate color budget draw failed");
    };
    for (unsigned i = 0; i < 255; ++i) draw_variant(i);
    require(stats().entries == 256 && stats().uploads == 1,
            "immediate color variants duplicated geometry or evicted entries early");
    opendrip::hud_gl_reset_immediate_text_cache_stats(*hud);
    require(read_text(*hud, text) == white_pixels, "cached color changed at the entry limit");
    draw_variant(255);
    draw_variant(0);
    require(stats().entries == 256 && stats().hits == 1 && stats().misses == 2 &&
                stats().color_uploads == 2 && !stats().uploads && read_text(*hud, text) == white_pixels,
            "eviction did not keep the recently used color and its shared geometry");
    for (int i = 0; i < 100; ++i) opendrip::hud_gl_advance_immediate_text_cache(*hud);

    // Space padding exercises the byte budget independently of the vertex count.
    const auto padded_run = [&](int index, std::size_t size) {
        std::string label = std::to_string(index);
        label.resize(size, ' ');
        auto padded = text;
        padded.text = label.c_str();
        require(opendrip::hud_gl_draw_font_text(*hud, padded, projection.data(), 1, style),
                "padded immediate draw failed");
    };
    opendrip::hud_gl_reset_immediate_text_cache_stats(*hud);
    for (int i = 0; i < 65; ++i) padded_run(i, 2048);
    padded_run(64, 2048);
    padded_run(0, 2048);
    padded_run(0, 2049);
    require(stats().entries == 64 && stats().misses == 66 && stats().uploads == 66 && stats().hits == 1,
            "immediate text byte limits or streaming fallback changed");
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the immediate cache probe");
}

void verify_hud_font_sampler_handoff() {
    constexpr GLuint font_unit = 4;
    constexpr GLenum sampler_binding = 0x8919;
    using SamplerNames = void (APIENTRY*)(GLsizei, GLuint*);
    const auto generate = fragment_probe_proc<SamplerNames>("glGenSamplers");
    const auto remove = fragment_probe_proc<void (APIENTRY*)(GLsizei, const GLuint*)>("glDeleteSamplers");
    const auto bind = fragment_probe_proc<void (APIENTRY*)(GLuint, GLuint)>("glBindSampler");
    const auto parameter = fragment_probe_proc<void (APIENTRY*)(GLuint, GLenum, GLint)>("glSamplerParameteri");
    const auto active = fragment_probe_proc<void (APIENTRY*)(GLenum)>("glActiveTexture");
    require(generate && remove && bind && parameter && active, "missing font sampler probe entry points");

    GLuint sampler = 0;
    generate(1, &sampler);
    require(sampler != 0, "could not create the font sampler probe");
    // The font atlases have only level zero. A sampler that requires mipmaps makes them incomplete.
    parameter(sampler, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    const auto projection = opendrip::hud_pixel_projection(32, 32);
    const opendrip::HudFontStyle style{true, false, 0.0f};
    const OpenDripHudText text{"A", 8, 8, 24, 0xffffffffU};
    const opendrip::HudFontIcon icon{'!', 8, 8, 24, 0xffffffffU, true};
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(
        opendrip_hud_gl_create(), opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create the font sampler probe renderer");

    glViewport(0, 0, 64, 64);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0);
    const auto verify = [&](const auto& draw, const char* failure) {
        for (const auto binding : {0U, sampler}) {
            bind(font_unit, binding);
            active(texture0 + 2);
            glClear(GL_COLOR_BUFFER_BIT);
            require(draw(), "could not draw the font sampler probe");
            GLint unit = 0;
            glGetIntegerv(active_texture, &unit);
            require(unit == static_cast<GLint>(texture0 + 2), "font submission changed the active texture unit");
            active(texture0 + font_unit);
            GLint observed = 0;
            glGetIntegerv(sampler_binding, &observed);
            require(observed == static_cast<GLint>(binding), "font submission changed the host sampler binding");
            std::array<GLubyte, 64 * 64 * 4> pixels{};
            glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            const bool visible = std::any_of(pixels.begin(), pixels.end(), [](GLubyte value) { return value != 0; });
            require(visible == (binding == 0), failure);
        }
    };
    verify([&] { return opendrip::hud_gl_draw_font_text(*hud, text, projection.data(), 1, style); },
           "immediate text did not sample through the host sampler");
    verify([&] { return opendrip::hud_gl_draw_font_icons(*hud, &icon, 1, projection.data(), 1, false); },
           "inline icon did not sample through the host sampler");
    if (opendrip::hud_gl_uses_batched_text(*hud)) {
        verify([&] { return opendrip::hud_gl_draw_font_fragments(*hud, {{text, style}}, projection.data(), 1, false); },
               "batched text did not sample through the host sampler");
    }
    bind(font_unit, 0);
    active(texture0);
    remove(1, &sampler);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the font sampler probe");
}

void verify_hud_font_raster_policy() {
    using BindFramebuffer = void (APIENTRY*)(GLenum, GLuint);
    using StencilFunc = void (APIENTRY*)(GLenum, GLenum, GLint, GLuint);
    const auto bind = fragment_probe_proc<BindFramebuffer>("glBindFramebuffer");
    const auto stencil_func = fragment_probe_proc<StencilFunc>("glStencilFuncSeparate");
    require(bind && stencil_func, "missing HUD font raster probe entry points");

    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(
        opendrip_hud_gl_create(), opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create the HUD font raster probe renderer");
    GlBlurWork work;
    struct Probe {
        OpenDripHudGl& hud;
        GlBlurWork& work;
        BindFramebuffer bind;
        bool combined = false;

        static int stage(void* context, OpenDripHudLayer layer) {
            auto& probe = *static_cast<Probe*>(context);
            if (layer == OPENDRIP_HUD_COMBINED) {
                probe.combined = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
            }
            if (layer != OPENDRIP_HUD_ELEMENTS) {
                return 1;
            }
            const GLuint elements = static_cast<GLuint>(framebuffer());
            const auto stencil = probe.work.shared_target(opendrip::SharedTarget::hud_scene_effect).framebuffer;
            const auto projection = opendrip::hud_pixel_projection(32, 32);
            const opendrip::HudFontStyle style{true, false, 0.0f};
            const OpenDripHudText text{"A", 8, 8, 24, 0xffffffffU};
            const opendrip::HudFontIcon icon{'!', 8, 8, 24, 0xffffffffU, true};
            const std::vector<opendrip::HudEquipmentIcon> equipment{{8, 8, 24, 0xffffffffU, 0x05, false}};
            const auto verify = [&](const auto& draw) {
                struct Trial {
                    GLenum face;
                    GLenum winding;
                    GLboolean depth;
                    GLboolean stencil;
                    bool visible;
                };
                for (const auto& trial : {Trial{GL_BACK, GL_CCW, GL_TRUE, GL_FALSE, false},
                                          Trial{GL_BACK, GL_CCW, GL_FALSE, GL_TRUE, false},
                                          Trial{GL_FRONT, GL_CCW, GL_FALSE, GL_FALSE, false},
                                          Trial{GL_BACK, GL_CW, GL_FALSE, GL_FALSE, false},
                                          Trial{GL_BACK, GL_CCW, GL_FALSE, GL_FALSE, true}}) {
                    probe.bind(framebuffer_target, trial.stencil ? stencil : elements);
                    constexpr GLfloat transparent[4]{};
                    driver_clear_buffer(GL_COLOR, 0, transparent);
                    (trial.depth ? glEnable : glDisable)(GL_DEPTH_TEST);
                    (trial.stencil ? glEnable : glDisable)(GL_STENCIL_TEST);
                    glDisable(GL_CULL_FACE);
                    glCullFace(trial.face);
                    glFrontFace(trial.winding);
                    require(draw(), "could not draw the HUD font raster probe");
                    const HudRasterState expected{trial.depth, GL_TRUE, trial.stencil, GL_FALSE};
                    GLint face = 0, winding = 0;
                    glGetIntegerv(GL_CULL_FACE_MODE, &face);
                    glGetIntegerv(GL_FRONT_FACE, &winding);
                    require(hud_raster_state() == expected && face == static_cast<GLint>(trial.face) &&
                            winding == static_cast<GLint>(trial.winding), "font submission changed the raster policy");
                    std::array<GLubyte, 64 * 64 * 4> pixels{};
                    glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
                    require(std::any_of(pixels.begin(), pixels.end(), [](GLubyte value) { return value != 0; }) ==
                                trial.visible, "font pixels disagreed with depth, stencil or face culling");
                }
            };
            verify([&] { return opendrip::hud_gl_draw_font_text(probe.hud, text, projection.data(), 1, style); });
            verify([&] { return opendrip::hud_gl_draw_font_icons(probe.hud, &icon, 1, projection.data(), 1, false); });
            verify([&] { return opendrip::hud_gl_draw_equipment_icons(probe.hud, equipment, projection.data()); });
            if (opendrip::hud_gl_uses_batched_text(probe.hud)) {
                verify([&] {
                    return opendrip::hud_gl_draw_font_fragments(probe.hud, {{text, style}}, projection.data(), 1, false);
                });
            }
            return 1;
        }
    } probe{*hud, work, bind};

    const auto original = hud_raster_state();
    GLint depth_func = 0, face = 0, winding = 0;
    glGetIntegerv(GL_DEPTH_FUNC, &depth_func);
    glGetIntegerv(GL_CULL_FACE_MODE, &face);
    glGetIntegerv(GL_FRONT_FACE, &winding);
    std::array<GLint, 3> front{}, back{};
    glGetIntegerv(GL_STENCIL_FUNC, &front[0]);
    glGetIntegerv(GL_STENCIL_REF, &front[1]);
    glGetIntegerv(GL_STENCIL_VALUE_MASK, &front[2]);
    glGetIntegerv(0x8800, &back[0]); // GL_STENCIL_BACK_FUNC
    glGetIntegerv(0x8ca3, &back[1]); // GL_STENCIL_BACK_REF
    glGetIntegerv(0x8ca4, &back[2]); // GL_STENCIL_BACK_VALUE_MASK
    glDepthFunc(GL_NEVER);
    glStencilFunc(GL_NEVER, 0, 0xff);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    const auto incoming = hud_raster_state();
    const OpenDripHudGlFrameV1 frame{sizeof(frame), 1000, 1, 0, &probe, Probe::stage, nullptr, nullptr};
    require(opendrip::hud_gl_draw_window_frame(*hud, frame, work, 64, 64, nullptr, false) == OPENDRIP_OK &&
            probe.combined && hud_raster_state() == incoming,
            "window HUD frame did not keep font culling through composition and restore the caller");

    glDepthFunc(static_cast<GLenum>(depth_func));
    glCullFace(static_cast<GLenum>(face));
    glFrontFace(static_cast<GLenum>(winding));
    stencil_func(GL_FRONT, static_cast<GLenum>(front[0]), front[1], static_cast<GLuint>(front[2]));
    stencil_func(GL_BACK, static_cast<GLenum>(back[0]), back[1], static_cast<GLuint>(back[2]));
    (original[1] ? glEnable : glDisable)(GL_CULL_FACE);
    glDepthMask(original[3]);
    require(work.stop() && glGetError() == GL_NO_ERROR, "OpenGL reported an error in the HUD font raster probe");
}

void verify_radar_translated_markers() {
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(
        opendrip_hud_gl_create(), opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create the radar renderer");
    const auto projection = opendrip::hud_pixel_projection(32.0f, 32.0f);
    OpenDripJvmHudSettingsV1 settings{};
    settings.accent_green = 1.0f;
    opendrip::HudRadar radar;
    radar.settings.radius = 50;
    radar.view.emplace();
    radar.points.push_back({{}, {}, 1.0f, 0.0f, 0.0f});

    struct MarkerCase {
        float scale;
        int x, y;
    };
    constexpr MarkerCase cases[]{{0.01f, 2, 1}, {0.02f, 4, 3}, {0.03f, 6, 4}};
    const auto read_pixel = [](int x, int y) {
        std::array<GLubyte, 4> color{};
        glReadPixels(x, 63 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, color.data());
        return color;
    };
    glViewport(0, 0, 64, 64);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
    glClearColor(0, 0, 0, 0);
    for (const bool legacy : {false, true}) {
        for (const auto& test : cases) {
            radar.settings.scale = test.scale;
            for (const bool clipped : {false, true}) {
                glDisable(GL_SCISSOR_TEST);
                glClear(GL_COLOR_BUFFER_BIT);
                if (clipped) {
                    glScissor(8, 0, 56, 64);
                    glEnable(GL_SCISSOR_TEST);
                }
                require(opendrip::draw_hud_radar(*hud, radar, settings, 12.5f, 32, 32, projection.data(), false, legacy),
                        "could not draw the translated radar marker");
                const auto marker = read_pixel(test.x, test.y);
                require(marker[0] == (clipped ? 0 : 255) && marker[1] == 0 && marker[2] == 0,
                        "radar marker visibility differed from the transformed viewport or scissor");
                const auto self = read_pixel(10 + static_cast<int>(100 * test.scale),
                                             10 + static_cast<int>(75 * test.scale));
                require(self[1] == 255, "radar self marker was lost");
            }
        }
    }
    glDisable(GL_SCISSOR_TEST);

    const auto gen_queries = fragment_probe_proc<void (APIENTRY*)(GLsizei, GLuint*)>("glGenQueries");
    const auto begin_query = fragment_probe_proc<void (APIENTRY*)(GLenum, GLuint)>("glBeginQuery");
    const auto end_query = fragment_probe_proc<void (APIENTRY*)(GLenum)>("glEndQuery");
    const auto query_result = fragment_probe_proc<void (APIENTRY*)(GLuint, GLenum, GLuint*)>("glGetQueryObjectuiv");
    const auto delete_queries = fragment_probe_proc<void (APIENTRY*)(GLsizei, const GLuint*)>("glDeleteQueries");
    require(gen_queries && begin_query && end_query && query_result && delete_queries, "missing radar query entry points");
    constexpr GLenum primitives_generated = 0x8c87;
    constexpr GLenum result = 0x8866;
    GLuint query = 0;
    gen_queries(1, &query);
    radar.settings.scale = 1.0f;
    for (const int width : {8, 12}) {
        const float half_width = static_cast<float>(width) * 0.5f;
        const auto narrow_projection = opendrip::hud_pixel_projection(half_width, 32);
        glViewport(0, 0, width, 64);
        begin_query(primitives_generated, query);
        const bool drawn = opendrip::draw_hud_radar(*hud, radar, settings, 12.5f, half_width, 32,
                                                    narrow_projection.data(), false, false);
        end_query(primitives_generated);
        GLuint primitives = 0;
        query_result(query, result, &primitives);
        require(drawn && primitives == 12, "radar omitted a rectangle outside the logical viewport");
    }
    delete_queries(1, &query);
    glViewport(0, 0, 64, 64);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the radar marker probe");
}

void verify_radar_window_raster() {
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(
        opendrip_hud_gl_create(), opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create the window radar renderer");
    struct Probe {
        OpenDripHudGl& renderer;
        opendrip::HudRadar radar;
        OpenDripJvmHudSettingsV1 settings{};
        bool legacy = false;

        static int draw(void* context, OpenDripHudLayer layer) {
            auto& probe = *static_cast<Probe*>(context);
            if (layer != OPENDRIP_HUD_ROWS) {
                return 1;
            }
            const auto projection = opendrip::hud_pixel_projection(32, 32);
            return opendrip::draw_hud_radar(probe.renderer, probe.radar, probe.settings, 12.5f, 32, 32,
                                          projection.data(), false, probe.legacy);
        }
    } probe{*hud, {}};
    probe.radar.settings.radius = 50;
    probe.radar.settings.scale = 0.25f;
    probe.radar.view.emplace();
    probe.radar.points.push_back({{6, 0, 8}, {6, 0, 8}, 1.0f, 0.0f, 0.0f});
    GlBlurWork work;
    OpenDripHudGlFrameV1 frame{sizeof(frame), 100, 1, 0, &probe, Probe::draw, nullptr, nullptr};
    glViewport(0, 0, 64, 64);
    const auto original = hud_raster_state();
    GLfloat original_width = 1;
    std::array<GLfloat, 2> line_width_range{};
    glGetFloatv(GL_LINE_WIDTH, &original_width);
    glGetFloatv(0x846e, line_width_range.data()); // GL_ALIASED_LINE_WIDTH_RANGE
    const auto host_width = line_width_range[1] >= 2.0f ? 2.0f : 1.0f;
    glDepthMask(GL_FALSE);
    for (const bool legacy : {false, true}) {
        probe.legacy = legacy;
        for (const GLboolean cull : {GL_FALSE, GL_TRUE}) {
            for (const GLboolean stencil : {GL_FALSE, GL_TRUE}) {
                glLineWidth(host_width);
                glEnable(GL_DEPTH_TEST);
                (cull ? glEnable : glDisable)(GL_CULL_FACE);
                (stencil ? glEnable : glDisable)(GL_STENCIL_TEST);
                std::vector<HudRasterDraw> draws;
                active_hud_raster_trace = &draws;
                const auto status = opendrip::hud_gl_draw_window_frame(*hud, frame, work, 64, 64, nullptr, legacy);
                active_hud_raster_trace = nullptr;
                frame.time_ms += 100;
                require(status == OPENDRIP_OK && draws.size() >= 7, "window radar did not draw all of its passes");

                const auto mask = static_cast<GLint>(work.shared_target(opendrip::SharedTarget::hud_mask).framebuffer);
                const auto rows = static_cast<GLint>(work.shared_target(opendrip::SharedTarget::hud_rows).framebuffer);
                const HudRasterState incoming{GL_TRUE, cull, stencil, GL_FALSE};
                const HudRasterState after_mask{GL_FALSE, cull, stencil, GL_FALSE};
                require(draws[0].framebuffer == mask && draws[0].state == incoming && draws[0].line_width == host_width,
                        "window radar mask did not inherit the host raster tests");
                constexpr std::array<GLenum, 6> modes{
                    GL_TRIANGLE_STRIP, GL_TRIANGLE_STRIP, GL_LINES, GL_LINES, GL_TRIANGLE_STRIP, GL_TRIANGLE_STRIP,
                };
                for (std::size_t index = 0; index < modes.size(); ++index) {
                    const auto& draw = draws[index + 1];
                    const auto mode = modes[index];
                    const auto width = legacy && index >= 2 ? 1.0f : host_width;
                    require(draw.framebuffer == rows && draw.state == after_mask && draw.primitive == mode &&
                            draw.count == (mode == GL_LINES ? 2 : 4) && draw.line_width == width,
                            "window radar did not preserve the post-mask raster state or submit its individual axes");
                }
                GLfloat width = 1;
                glGetFloatv(GL_LINE_WIDTH, &width);
                require(hud_raster_state() == incoming && width == (legacy ? 1.0f : host_width),
                        "window radar returned the wrong raster state or line width");
            }
        }
    }
    (original[0] ? glEnable : glDisable)(GL_DEPTH_TEST);
    (original[1] ? glEnable : glDisable)(GL_CULL_FACE);
    (original[2] ? glEnable : glDisable)(GL_STENCIL_TEST);
    glDepthMask(original[3]);
    glLineWidth(original_width);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the window radar raster probe");
}

void verify_window_arrow_raster() {
    using BindFramebuffer = void (APIENTRY*)(GLenum, GLuint);
    using StencilFunc = void (APIENTRY*)(GLenum, GLenum, GLint, GLuint);
    const auto bind = fragment_probe_proc<BindFramebuffer>("glBindFramebuffer");
    const auto stencil_func = fragment_probe_proc<StencilFunc>("glStencilFuncSeparate");
    require(bind && stencil_func, "missing HUD arrow fixture entry points");
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(
        opendrip_hud_gl_create(), opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create the HUD arrow renderer");
    GlBlurWork work;
    struct Probe {
        OpenDripHudGl& hud;
        GlBlurWork& work;
        BindFramebuffer bind;
        bool stencil_target = false;
        bool has_color = false;

        static int stage(void* context, OpenDripHudLayer layer) {
            auto& probe = *static_cast<Probe*>(context);
            if (layer != OPENDRIP_HUD_ELEMENTS) {
                return 1;
            }
            if (probe.stencil_target) {
                probe.bind(framebuffer_target,
                           probe.work.shared_target(opendrip::SharedTarget::hud_scene_effect).framebuffer);
            }
            const auto scissor = glIsEnabled(GL_SCISSOR_TEST);
            glDisable(GL_SCISSOR_TEST);
            constexpr GLfloat transparent[4]{};
            driver_clear_buffer(GL_COLOR, 0, transparent);
            if (scissor) {
                glEnable(GL_SCISSOR_TEST);
            }
            const auto projection = opendrip::hud_pixel_projection(32, 32);
            const std::vector<opendrip::FireballWarningArrow> arrows{{16, 16, 6, 7.5f, 0, 1, 0, 0, 0.75f}};
            if (!opendrip::hud_gl_draw_arrows(probe.hud, arrows, projection.data())) {
                return 0;
            }
            std::array<GLubyte, 64 * 64> red{};
            glReadPixels(0, 0, 64, 64, GL_RED, GL_UNSIGNED_BYTE, red.data());
            probe.has_color = std::any_of(red.begin(), red.end(), [](GLubyte v) { return v != 0; });
            return 1;
        }
    } probe{*hud, work, bind};

    const auto original = hud_raster_state();
    const auto original_scissor = glIsEnabled(GL_SCISSOR_TEST);
    const auto original_box = rectangle(GL_SCISSOR_BOX);
    GLint depth_func = 0, face = 0, winding = 0;
    glGetIntegerv(GL_DEPTH_FUNC, &depth_func);
    glGetIntegerv(GL_CULL_FACE_MODE, &face);
    glGetIntegerv(GL_FRONT_FACE, &winding);
    std::array<GLint, 3> front{}, back{};
    glGetIntegerv(GL_STENCIL_FUNC, &front[0]);
    glGetIntegerv(GL_STENCIL_REF, &front[1]);
    glGetIntegerv(GL_STENCIL_VALUE_MASK, &front[2]);
    glGetIntegerv(0x8800, &back[0]); // GL_STENCIL_BACK_FUNC
    glGetIntegerv(0x8ca3, &back[1]); // GL_STENCIL_BACK_REF
    glGetIntegerv(0x8ca4, &back[2]); // GL_STENCIL_BACK_VALUE_MASK
    glViewport(0, 0, 64, 64);
    glDepthFunc(GL_NEVER);
    glDepthMask(GL_FALSE);
    glStencilFunc(GL_NEVER, 0, 0xff);
    glFrontFace(GL_CCW);
    glScissor(0, 0, 4, 4);

    struct Trial {
        HudRasterState raster;
        GLenum face;
        bool scissor;
        bool visible;
    };
    constexpr Trial trials[]{
        {{GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE}, GL_FRONT, false, true},
        {{GL_FALSE, GL_TRUE, GL_FALSE, GL_FALSE}, GL_BACK, false, true},
        {{GL_FALSE, GL_TRUE, GL_FALSE, GL_FALSE}, GL_FRONT, false, false},
        {{GL_TRUE, GL_TRUE, GL_FALSE, GL_FALSE}, GL_BACK, false, false},
        {{GL_FALSE, GL_TRUE, GL_TRUE, GL_FALSE}, GL_BACK, false, false},
        {{GL_FALSE, GL_TRUE, GL_FALSE, GL_FALSE}, GL_BACK, true, false},
    };
    ArrowMeshTrace mesh_trace;
    OpenDripHudGlFrameV1 frame{sizeof(frame), 100, 1, 0, &probe, Probe::stage, nullptr, nullptr};
    for (const auto& [raster, cull_face, scissor, visible] : trials) {
        (raster[0] ? glEnable : glDisable)(GL_DEPTH_TEST);
        (raster[1] ? glEnable : glDisable)(GL_CULL_FACE);
        (raster[2] ? glEnable : glDisable)(GL_STENCIL_TEST);
        (scissor ? glEnable : glDisable)(GL_SCISSOR_TEST);
        glCullFace(cull_face);
        probe.stencil_target = raster[2];
        std::vector<HudRasterDraw> draws;
        active_arrow_mesh = &mesh_trace;
        active_hud_raster_trace = &draws;
        const auto status = opendrip::hud_gl_draw_window_frame(*hud, frame, work, 64, 64, nullptr, false);
        active_hud_raster_trace = nullptr;
        active_arrow_mesh = nullptr;
        frame.time_ms += 100;
        require(status == OPENDRIP_OK && probe.has_color == visible,
                "HUD arrow pixels disagreed with depth, stencil, face culling or scissor");
        require(!draws.empty() && draws.front().primitive == GL_TRIANGLES && draws.front().state == raster &&
                hud_raster_state() == raster && (glIsEnabled(GL_SCISSOR_TEST) != GL_FALSE) == scissor,
                "HUD arrow failed to carry its raster state through the draw");
    }
    require(mesh_trace.draws == std::size(trials), "HUD arrow did not submit once per window draw");

    (original[0] ? glEnable : glDisable)(GL_DEPTH_TEST);
    (original[1] ? glEnable : glDisable)(GL_CULL_FACE);
    (original[2] ? glEnable : glDisable)(GL_STENCIL_TEST);
    (original_scissor ? glEnable : glDisable)(GL_SCISSOR_TEST);
    glScissor(original_box[0], original_box[1], original_box[2], original_box[3]);
    glDepthMask(original[3]);
    glDepthFunc(static_cast<GLenum>(depth_func));
    glCullFace(static_cast<GLenum>(face));
    glFrontFace(static_cast<GLenum>(winding));
    stencil_func(GL_FRONT, static_cast<GLenum>(front[0]), front[1], static_cast<GLuint>(front[2]));
    stencil_func(GL_BACK, static_cast<GLenum>(back[0]), back[1], static_cast<GLuint>(back[2]));
    require(work.stop() && glGetError() == GL_NO_ERROR, "OpenGL reported an error in the window HUD arrow probe");
}

void verify_equipment_atlas_sharing() {
    constexpr opendrip::FireballWarningMatrix identity{1, 0, 0, 0, 0, 1, 0, 0,
                                                       0, 0, 1, 0, 0, 0, 0, 1};
    constexpr opendrip::FireballWarningCamera camera{{}, identity, identity, 1.0f};
    constexpr opendrip::DroppedItemLabelPose pose{0, 0, 0, 0, 0, 0, true};
    const auto projection = opendrip::hud_pixel_projection(32, 32);
    opendrip::WorldGlyphBatch batch;
    batch.append(opendrip::PlayerTagEquipmentIcon{{{}, {}, {}, 0, false, false, true},
                                                   0xffffffffu, 0x05, false, false});
    const std::vector<opendrip::HudEquipmentIcon> blank{{2, 2, 8, 0xffffffffu, 0, false}};
    const std::vector<opendrip::HudEquipmentIcon> plain{{2, 2, 8, 0xffffffffu, 0x05, false}};
    const auto activate = fragment_probe_proc<void (APIENTRY*)(GLenum)>("glActiveTexture");
    const auto bind_sampler = fragment_probe_proc<void (APIENTRY*)(GLuint, GLuint)>("glBindSampler");
    const auto generate_sampler = fragment_probe_proc<void (APIENTRY*)(GLsizei, GLuint*)>("glGenSamplers");
    const auto delete_sampler = fragment_probe_proc<void (APIENTRY*)(GLsizei, const GLuint*)>("glDeleteSamplers");
    require(activate && bind_sampler && generate_sampler && delete_sampler, "missing equipment GL entry point");
    GLuint host_texture = 0, host_sampler = 0;
    glGenTextures(1, &host_texture);
    generate_sampler(1, &host_sampler);
    activate(texture0 + 5);
    glBindTexture(GL_TEXTURE_2D, host_texture);
    bind_sampler(5, host_sampler);
    activate(texture0 + 2);

    const auto check_host_binding = [&] {
        GLint unit = 0, texture = 0, sampler = 0;
        glGetIntegerv(active_texture, &unit);
        require(unit == static_cast<GLint>(texture0 + 2), "equipment draw changed the active texture unit");
        activate(texture0 + 5);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        glGetIntegerv(0x8919, &sampler); // GL_SAMPLER_BINDING
        require(texture == static_cast<GLint>(host_texture) && sampler == static_cast<GLint>(host_sampler),
                "equipment draw changed the host texture or sampler on unit 5");
        activate(texture0 + 2);
    };

    glViewport(0, 0, 64, 64);
    for (const bool world_first : {false, true}) {
        std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(
            opendrip_hud_gl_create(), opendrip_hud_gl_destroy);
        require(hud != nullptr, "could not create the HUD equipment renderer");
        opendrip::DroppedItemLabelsGl world;
        std::vector<AtlasUpload> uploads;
        atlas_uploads = &uploads;
        const auto draw_hud = [&](const auto& icons) {
            require(opendrip::hud_gl_draw_equipment_icons(*hud, icons, projection.data()),
                    "could not draw HUD equipment");
            check_host_binding();
        };
        const auto draw_world = [&] {
            require(world.draw_world_glyphs(batch, 1, camera, pose, {}), "could not draw world equipment");
            check_host_binding();
        };
        draw_hud(std::vector<opendrip::HudEquipmentIcon>{});
        require(uploads.empty(), "empty HUD equipment batch uploaded a texture");
        if (world_first) {
            draw_world();
        } else {
            draw_hud(blank);
        }
        draw_world();
        draw_hud(plain);
        const auto find_upload = [&](GLsizei width) {
            return std::find_if(uploads.begin(), uploads.end(), [&](const AtlasUpload& upload) {
                return upload.width == width;
            });
        };
        const auto glint_upload = find_upload(opendrip::world_glyph_glint_width);
        const auto equipment_upload = find_upload(768);
        require(glint_upload != uploads.end() && glint_upload->unit == static_cast<GLint>(texture0 + 5),
                "equipment submission did not upload the glint atlas on unit 5");
        const auto atlas = glint_upload->texture;
        const auto equipment_atlas = equipment_upload != uploads.end() ? equipment_upload->texture : 0;
        const auto expected_uploads = equipment_atlas ? 2u : 1u;
        require(uploads.size() == expected_uploads, "HUD and world equipment uploaded separate atlases");
        const auto upload_count = uploads.size();
        draw_hud(plain);
        draw_world();
        atlas_uploads = nullptr;
        require(uploads.size() == upload_count, "repeated equipment draws re-uploaded an atlas");
        if (world_first) {
            require(world.stop(), "could not release the world equipment renderer");
            require(glIsTexture(atlas), "world renderer deleted the HUD glint atlas");
            if (equipment_atlas) {
                require(glIsTexture(equipment_atlas), "world renderer deleted the HUD icon atlas");
            }
            hud.reset();
        } else {
            hud.reset();
            require(glIsTexture(atlas), "HUD renderer deleted the world glint atlas");
            if (equipment_atlas) {
                require(glIsTexture(equipment_atlas), "HUD renderer deleted the world icon atlas");
            }
            require(world.stop(), "could not release the world equipment renderer");
        }
        require(!glIsTexture(atlas), "the last equipment renderer left its glint atlas allocated");
        if (equipment_atlas) {
            require(!glIsTexture(equipment_atlas), "the last equipment renderer left its icon atlas allocated");
        }
    }
    glDeleteTextures(1, &host_texture);
    delete_sampler(1, &host_sampler);
    activate(texture0);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the shared equipment atlas probe");
}

void verify_bed_backdrop_raster_policy() {
    constexpr std::array<int, 2> size{64, 64};
    constexpr std::array<double, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    struct Probe {
        OpenDripHudGl& renderer;
        opendrip::HudBedLabels labels;

        static int stage(void* context, OpenDripHudLayer layer) {
            if (layer != OPENDRIP_HUD_ELEMENTS) {
                return 1;
            }
            auto& probe = *static_cast<Probe*>(context);
            opendrip::HudElementGlyphs foreground;
            return opendrip::draw_hud_bed_labels(probe.renderer, probe.labels, 64.0f, 64.0f,
                                                  true, false, foreground);
        }
    };
    const opendrip::BedLabelWorld world{
        nullptr,
        [](void*, int x, int z, int, int, std::vector<opendrip::BedBlockPos>& positions) {
            if (x == 0 && z == 0) {
                positions.push_back({0, 0, 0});
            }
            return true;
        },
        [](void*, opendrip::BedBlockPos position, opendrip::BedBlockRead) -> std::optional<opendrip::BedBlock> {
            if (position == opendrip::BedBlockPos{0, 0, 0} || position == opendrip::BedBlockPos{1, 0, 0}) {
                return opendrip::BedBlock{26};
            }
            return std::nullopt;
        },
        nullptr,
        [](void*, opendrip::BedLabelPositionRead) -> std::optional<std::array<double, 3>> {
            return std::array{1.0, 1.0, 0.5};
        },
    };

    GlBlurWork work;
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(
        opendrip_hud_gl_create(), opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create a Bed Plates raster-state renderer");
    Probe probe{*hud, {}};
    probe.labels.view = opendrip::BedLabelView{{1.0, 1.0, 0.5}, identity, identity, 0.0f, 0.0f, 0.0f};
    probe.labels.unprotected_text.clear();
    for (int age = 0; age < 76; ++age) {
        probe.labels.world.tick(age, world);
    }
    require(probe.labels.world.labels().size() == 1, "could not publish a Bed Plates label");

    OpenDripHudGlFrameV1 frame{sizeof(frame), 100, 1, 0, &probe, Probe::stage, nullptr, nullptr};
    const auto original = hud_raster_state();
    const auto set_raster = [](const HudRasterState& state) {
        (state[0] ? glEnable : glDisable)(GL_DEPTH_TEST);
        (state[1] ? glEnable : glDisable)(GL_CULL_FACE);
        (state[2] ? glEnable : glDisable)(GL_STENCIL_TEST);
        glDepthMask(state[3]);
    };
    const HudRasterState incoming{GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE};
    for (const bool window : {false, true}) {
        set_raster(incoming);
        glViewport(0, 0, size[0], size[1]);
        std::vector<HudRasterDraw> draws;
        active_hud_instanced_raster_trace = &draws;
        frame.time_ms += 100;
        const int result = window
            ? opendrip::hud_gl_draw_window_frame(*hud, frame, work, size[0], size[1], nullptr, false)
            : opendrip_hud_gl_draw_frame(hud.get(), &frame);
        active_hud_instanced_raster_trace = nullptr;
        const HudRasterState expected = window ? incoming : HudRasterState{GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE};
        require(result == OPENDRIP_OK && hud_raster_state() == incoming,
                "Bed Plates changed the caller's raster state");
        require(draws.size() == 1 && draws.front().primitive == GL_TRIANGLE_STRIP && draws.front().count == 4 &&
                draws.front().state == expected, "Bed Plates drew the backdrop with the wrong raster state");
    }
    set_raster(original);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the Bed Plates raster-state probe");
}

void verify_chat_window_raster_policy() {
    constexpr std::array<int, 2> size{64, 64};
    struct Probe {
        OpenDripHudGl& renderer;
        opendrip::HudPanel panel;
        HudRasterState after_panel{};
        bool legacy = false;
        bool after_alpha_test = false;

        static int stage(void* context, OpenDripHudLayer layer) {
            if (layer != OPENDRIP_HUD_ROWS) {
                return 1;
            }
            auto& probe = *static_cast<Probe*>(context);
            const auto projection = opendrip::hud_pixel_projection(32.0f, 32.0f);
            OpenDripJvmHudSettingsV1 settings{};
            settings.rounded = 1;
            settings.mode = 1;
            opendrip::HudFontState font;
            opendrip::HudScissorState scissor(probe.renderer);
            if (probe.legacy) {
                glAlphaFunc(GL_NEVER, 0.25f);
                glEnable(GL_ALPHA_TEST);
            }
            const bool result = opendrip::draw_open_hud_panel(probe.renderer, probe.panel, settings, 32.0f, 32.0f,
                1, projection.data(), {64, 64}, probe.legacy, font, scissor);
            probe.after_panel = hud_raster_state();
            if (probe.legacy) {
                probe.after_alpha_test = glIsEnabled(GL_ALPHA_TEST) != GL_FALSE;
            }
            return result;
        }
    };

    GlBlurWork work;
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(opendrip_hud_gl_create(),
                                                                      opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create a Chat raster-state renderer");
    Probe probe{*hud, {}};
    probe.panel.unread.panel_open = 1;
    probe.panel.unread.panel_scale = 1.0f;
    probe.panel.border_state = 0;
    require(probe.panel.composer().insert("Chat", false), "could not seed a Chat composer draft");
    probe.panel.composer().edit(VK_LEFT, true, false);
    OpenDripHudGlFrameV1 frame{sizeof(frame), 100, 1, 0, &probe, Probe::stage, nullptr, nullptr};

    const auto original = hud_raster_state();
    GLint original_cull_face = 0;
    glGetIntegerv(GL_CULL_FACE_MODE, &original_cull_face);
    const auto set_raster = [](const HudRasterState& state) {
        (state[0] ? glEnable : glDisable)(GL_DEPTH_TEST);
        (state[1] ? glEnable : glDisable)(GL_CULL_FACE);
        (state[2] ? glEnable : glDisable)(GL_STENCIL_TEST);
        glDepthMask(state[3]);
    };
    const auto draw = [&] {
        glViewport(0, 0, size[0], size[1]);
        frame.time_ms += 100;
        return opendrip::hud_gl_draw_window_frame(*hud, frame, work, size[0], size[1], nullptr, probe.legacy);
    };
    glCullFace(GL_FRONT_AND_BACK);
    for (const HudRasterState incoming : {HudRasterState{GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE},
                                          HudRasterState{GL_TRUE, GL_FALSE, GL_FALSE, GL_TRUE}}) {
        set_raster(incoming);
        std::vector<HudRasterDraw> draws;
        active_hud_raster_trace = &draws;
        active_hud_instanced_raster_trace = &draws;
        const auto result = draw();
        active_hud_instanced_raster_trace = nullptr;
        active_hud_raster_trace = nullptr;
        require(result == OPENDRIP_OK && hud_raster_state() == incoming, "Chat changed the caller's raster state");

        const auto mask = static_cast<GLint>(work.shared_target(opendrip::SharedTarget::hud_mask).framebuffer);
        const auto rows = static_cast<GLint>(work.shared_target(opendrip::SharedTarget::hud_rows).framebuffer);
        const HudRasterState after_mask{GL_FALSE, incoming[1], incoming[2], incoming[3]};
        const HudRasterState after_draft{GL_FALSE, GL_TRUE, incoming[2], incoming[3]};
        std::vector<std::pair<GLint, HudRasterState>> observed;
        for (const auto& draw : draws) {
            if (draw.framebuffer == mask || draw.framebuffer == rows) {
                observed.emplace_back(draw.framebuffer, draw.state);
            }
        }
        // The indexed draft itself now appears between the composer and the selection.
        // It enables face culling before selection and caret submission (0x15573).
        const std::vector<std::pair<GLint, HudRasterState>> expected{{mask, incoming}, {rows, after_mask},
            {rows, after_mask}, {rows, after_mask}, {rows, after_draft}, {rows, after_draft}, {rows, after_draft}};
        require(std::count_if(draws.begin(), draws.end(), [&](const auto& draw) {
                    return draw.framebuffer == rows && !draw.instanced && draw.primitive == GL_TRIANGLES &&
                           draw.count == 4 * 6 && draw.state == after_draft;
                }) == 1,
                "Chat draft did not submit four indexed glyph quads with culling enabled");
        require(observed == expected && probe.after_panel == after_draft,
                "Chat did not carry raster tests across the mask, tint and composer draws");
    }
    glCullFace(static_cast<GLenum>(original_cull_face));
    set_raster(original);

    GLint profile = 0;
    glGetIntegerv(0x9126, &profile); // GL_CONTEXT_PROFILE_MASK
    if ((profile & 2) != 0) {
        const auto original_alpha_test = glIsEnabled(GL_ALPHA_TEST);
        probe.legacy = true;
        probe.panel.border_state.reset();
        require(draw() == OPENDRIP_OK && !probe.after_alpha_test && glIsEnabled(GL_ALPHA_TEST) == original_alpha_test,
                "legacy Chat tint did not disable and restore alpha testing");
    }
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the Chat raster-state replay");
}

void verify_chat_scissor_handoff() {
    GLint major = 0, minor = 0;
    glGetIntegerv(0x821b, &major);
    glGetIntegerv(0x821c, &minor);
    if (major < 4 || (major == 4 && minor < 1)) {
        return;
    }
    using ReadBox = void (APIENTRY*)(GLenum, GLuint, GLint*);
    using WriteBox = void (APIENTRY*)(GLuint, const GLint*);
    using ReadEnable = GLboolean (APIENTRY*)(GLenum, GLuint);
    using WriteEnable = void (APIENTRY*)(GLenum, GLuint);
    using State = std::array<GLint, 5>;
    struct Probe {
        OpenDripHudGl& hud;
        ReadBox read_box;
        ReadEnable read_enable;
        std::array<State, 2> inside{}, ended{};
        bool captured = false;

        State state(GLuint index) const {
            State result{read_enable(GL_SCISSOR_TEST, index)};
            read_box(GL_SCISSOR_BOX, index, result.data() + 1);
            return result;
        }

        static int stage(void* context, OpenDripHudLayer layer) {
            auto& probe = *static_cast<Probe*>(context);
            if (layer == OPENDRIP_HUD_ROWS) {
                opendrip::HudScissorState scissor(probe.hud);
                scissor.begin({7, 9, 19, 23});
                probe.inside = {probe.state(0), probe.state(1)};
                scissor.end();
                probe.ended = {probe.state(0), probe.state(1)};
                probe.captured = true;
            }
            return 1;
        }
    };
    const auto read_box = fragment_probe_proc<ReadBox>("glGetIntegeri_v");
    const auto write_box = fragment_probe_proc<WriteBox>("glScissorIndexedv");
    const auto read_enable = fragment_probe_proc<ReadEnable>("glIsEnabledi");
    const auto enable = fragment_probe_proc<WriteEnable>("glEnablei");
    const auto disable = fragment_probe_proc<WriteEnable>("glDisablei");
    require(read_box && write_box && read_enable && enable && disable, "missing indexed scissor entry points");
    std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(opendrip_hud_gl_create(),
                                                                      opendrip_hud_gl_destroy);
    require(hud != nullptr, "could not create the Chat scissor renderer");
    Probe probe{*hud, read_box, read_enable};
    const std::array original{probe.state(0), probe.state(1)};
    const auto viewport = rectangle(GL_VIEWPORT);
    const auto seed = [&](GLuint index, const State& state) {
        write_box(index, state.data() + 1);
        (state[0] ? enable : disable)(GL_SCISSOR_TEST, index);
    };
    constexpr State first{0, 1, 2, 37, 41}, second{1, 13, 15, 9, 12};
    constexpr State active{1, 7, 9, 19, 23}, closed{0, 7, 9, 19, 23};
    GlBlurWork work;
    OpenDripHudGlFrameV1 frame{sizeof(frame), 100, 1, 0, &probe, Probe::stage, nullptr, nullptr};
    for (const bool window : {false, true}) {
        seed(0, first);
        seed(1, second);
        glViewport(0, 0, 64, 64);
        probe.captured = false;
        const auto result = window ? opendrip::hud_gl_draw_window_frame(*hud, frame, work, 64, 64, nullptr, false)
                                   : opendrip_hud_gl_draw_frame(hud.get(), &frame);
        require(result == OPENDRIP_OK && probe.captured, "HUD skipped the Chat scissor callback");
        require(probe.inside == std::array{active, window ? active : second} &&
                    probe.ended == std::array{closed, window ? closed : second},
                "HUD did not apply Chat scissor to the expected viewport slots");
        require(probe.state(0) == (window ? closed : first) && probe.state(1) == (window ? closed : second),
                "HUD returned the wrong Chat scissor state");
        frame.time_ms += 100;
    }
    seed(0, original[0]);
    seed(1, original[1]);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the indexed Chat scissor replay");
}

void verify_chat_history_atlas_order(bool batched, bool external_atlases = false) {
    constexpr std::array<int, 2> frame{64, 64};
    constexpr float width = frame[0] / 2.0f;
    constexpr float height = frame[1] / 2.0f;
    const auto projection = opendrip::hud_pixel_projection(width, height);
    OpenDripJvmHudSettingsV1 settings{};
    settings.rounded = 1;
    settings.mode = 1;
    glViewport(0, 0, frame[0], frame[1]);

    for (const bool empty_first_title : {false, true}) {
        for (const bool first_has_marker : {false, true}) {
            std::unique_ptr<OpenDripHudGl, decltype(&opendrip_hud_gl_destroy)> hud(
                opendrip_hud_gl_create(), opendrip_hud_gl_destroy);
            require(hud && opendrip::hud_gl_uses_batched_text(*hud) == batched,
                    "could not create the requested chat font path");
            opendrip::HudPanel panel;
            panel.unread.panel_scale = 1.0f;
            panel.unread.panel_open = 1;
            const uint8_t first_kind = first_has_marker ? 1 : 0;
            const uint8_t second_kind = first_has_marker ? 0 : 1;
            panel.records.post({1, 0xffeeeeeeU, first_kind, 0, empty_first_title ? "" : "First", ""});
            panel.records.post({2, 0xffeeeeeeU, second_kind, 0, "Second", "Body"});

            std::vector<AtlasUpload> uploads;
            opendrip::HudFontState font;
            atlas_uploads = &uploads;
            const auto draw = [&] {
                opendrip::HudScissorState scissor(*hud);
                return opendrip::draw_open_hud_panel(*hud, panel, settings, width, height, 0, projection.data(),
                                                     frame, false, font, scissor);
            };
            const bool cold = draw();
            const bool warm = draw();
            atlas_uploads = nullptr;
            require(cold && warm, "could not draw the chat history atlas probe");

            const int text_width = external_atlases ? 1148 : opendrip::sdf_text_atlas::atlas_width;
            constexpr int icon_width = opendrip::hud_icon_atlas_size;
            constexpr GLint red8 = 0x8229;
            constexpr GLint rg8 = 0x822b;
            std::vector<std::pair<int, GLint>> font_uploads;
            for (const auto& upload : uploads) {
                if (upload.unit == static_cast<GLint>(texture0 + 5)) {
                    font_uploads.emplace_back(upload.width, upload.format);
                }
            }
            const bool icon_first = first_has_marker || (batched && empty_first_title);
            const std::pair<int, GLint> text{text_width, external_atlases ? GL_RGBA8 : rg8};
            const std::pair<int, GLint> icon{icon_width, external_atlases ? GL_RGBA8 : red8};
            const auto expected = icon_first ? std::vector{icon, text} : std::vector{text, icon};
            require(font_uploads == expected, "chat history uploaded unexpected font atlas formats or order");
        }
    }
    require(glGetError() == GL_NO_ERROR, "OpenGL reported an error in the chat history atlas probe");
}

}

namespace blur_work_fixture {

PROC WINAPI get_proc_address(LPCSTR name) {
    if (std::strcmp(name, "glActiveTexture") == 0) ++active_texture_queries;
    const auto proc = wglGetProcAddress(name);
    const auto value = reinterpret_cast<std::intptr_t>(proc);
    if (value >= -1 && value <= 3) {
        return proc;
    }
    PROC result = proc;
    if (std::strcmp(name, "glUseProgram") == 0) {
        std::memcpy(&driver_use_program, &proc, sizeof(proc));
        const UseProgram recorder = record_use_program;
        std::memcpy(&result, &recorder, sizeof(result));
    } else if (std::strcmp(name, "glBindFramebuffer") == 0) {
        std::memcpy(&driver_bind_framebuffer, &proc, sizeof(proc));
        const FramebufferBinder recorder = record_bind_framebuffer;
        std::memcpy(&result, &recorder, sizeof(result));
    } else if (std::strcmp(name, "glGetUniformLocation") == 0) {
        std::memcpy(&driver_uniform_location, &proc, sizeof(proc));
        const UniformLocationQuery recorder = record_uniform_query;
        std::memcpy(&result, &recorder, sizeof(result));
    } else if (std::strcmp(name, "glClearBufferfv") == 0) {
        static_assert(sizeof(proc) == sizeof(driver_clear_buffer));
        std::memcpy(&driver_clear_buffer, &proc, sizeof(proc));
        const ClearBuffer recorder = record_clear_buffer;
        std::memcpy(&result, &recorder, sizeof(result));
    } else if (std::strcmp(name, "glCheckFramebufferStatus") == 0) {
        static_assert(sizeof(proc) == sizeof(driver_check_framebuffer));
        std::memcpy(&driver_check_framebuffer, &proc, sizeof(proc));
        const CheckFramebuffer recorder = fail_fourth_framebuffer;
        std::memcpy(&result, &recorder, sizeof(result));
    } else if (std::strcmp(name, "glDispatchCompute") == 0) {
        static_assert(sizeof(proc) == sizeof(driver_dispatch_compute));
        std::memcpy(&driver_dispatch_compute, &proc, sizeof(proc));
        const DispatchCompute recorder = record_player_compute_eye;
        std::memcpy(&result, &recorder, sizeof(result));
    } else if (std::strcmp(name, "glDrawElementsInstanced") == 0) {
        static_assert(sizeof(proc) == sizeof(driver_draw_elements_instanced));
        std::memcpy(&driver_draw_elements_instanced, &proc, sizeof(proc));
        const DrawElementsInstanced recorder = record_instanced_raster_draw;
        std::memcpy(&result, &recorder, sizeof(result));
    }
    return result;
}

void APIENTRY clear(GLbitfield mask) {
    if (mask & GL_COLOR_BUFFER_BIT) {
        record_clear(GL_COLOR, mask);
    }
    if (mask & GL_DEPTH_BUFFER_BIT) {
        record_clear(GL_DEPTH, mask);
    }
    if (mask & GL_STENCIL_BUFFER_BIT) {
        record_clear(GL_STENCIL, mask);
    }
    if (active_depth_trace && mask == GL_DEPTH_BUFFER_BIT) {
        ++active_depth_trace->count;
        active_depth_trace->state = read_depth_state();
        active_depth_trace->cull = glIsEnabled(GL_CULL_FACE);
    }
    glClear(mask);
}

void APIENTRY draw_elements(GLenum mode, GLsizei count, GLenum type, const GLvoid* indices) {
    record_world_strip(mode, count, type, indices);
    record_arrow_mesh(mode, count, type, indices);
    record_hud_raster_draw(active_hud_raster_trace, mode, count);
    if (active_world_raster_trace) {
        active_world_raster_trace->push_back(read_world_raster_modes());
    }
    if (active_hud_output_trace && framebuffer() == 0) {
        require(mode == GL_TRIANGLE_STRIP && count == 4 && type == GL_UNSIGNED_SHORT && indices == nullptr,
                "cached HUD did not submit the indexed screen strip");
        active_hud_output_trace->push_back(hud_draw_buffers());
    }
    glDrawElements(mode, count, type, indices);
}

void APIENTRY bind_texture(GLenum target, GLuint name) {
    if (auto* trace = active_scene_bind; trace && target == GL_TEXTURE_2D && name == trace->name) {
        ++trace->attempts;
        trace->blend_enabled = glIsEnabled(GL_BLEND);
    }
    glBindTexture(target, name);
}

void APIENTRY tex_image_2d(GLenum target, GLint level, GLint internal_format, GLsizei width, GLsizei height,
                           GLint border, GLenum format, GLenum type, const GLvoid* pixels) {
    if (atlas_uploads) {
        GLint unit = 0, texture = 0;
        glGetIntegerv(active_texture, &unit);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        atlas_uploads->push_back({unit, static_cast<GLuint>(texture), width, internal_format});
    }
    glTexImage2D(target, level, internal_format, width, height, border, format, type, pixels);
}

}

int compare_block_bloom(const char* selection, const char* profile);

int main(int argc, char** argv) {
    if (argc >= 2 && std::strcmp(argv[1], "--block-bloom") == 0) {
        return argc == 4 ? compare_block_bloom(argv[2], argv[3]) : 2;
    }
    const bool chat_immediate = argc >= 2 && std::strcmp(argv[1], "--chat-history-immediate") == 0;
    const bool external_atlases = argc >= 2 && std::strcmp(argv[argc - 1], "--external-atlases") == 0;
    WglSurface surface;
    if (!surface.open(64, 64, 0, chat_immediate)) {
        return 77;
    }
    const auto has_gl = [](const char* name) {
        const auto address = reinterpret_cast<std::intptr_t>(wglGetProcAddress(name));
        return address < -1 || address > 3;
    };
    if (!has_gl("glBindFramebuffer") || !has_gl("glClearBufferfv")) {
        return 77;
    }
    try {
        if (chat_immediate) {
            verify_hud_immediate_text_cache();
            verify_chat_history_atlas_order(false, external_atlases);
            return 0;
        }
        verify_world_depth_clear();
        verify_world_raster_cache();
        verify_frame_handoff(surface);
        GLint major = 0, minor = 0;
        glGetIntegerv(0x821b, &major);
        glGetIntegerv(0x821c, &minor);
        const bool gpu_available = major > 4 || (major == 4 && minor >= 3);
        if (external_atlases) {
            if (!gpu_available) {
                return 77;
            }
            verify_equipment_atlas_sharing();
            verify_chat_history_atlas_order(true, true);
            return 0;
        }
        if (gpu_available) {
            verify_equipment_atlas_sharing();
            verify_chat_history_atlas_order(true);
            verify_player_published_eye();
        }
        if (major > 3 || (major == 3 && minor >= 3)) {
            if (has_gl(major >= 4 ? "glBlendFuncSeparatei" : "glBlendFuncSeparateiARB")) {
                verify_reach_history_depth();
                verify_world_layer_depth();
                verify_shared_source_depth_on_resize();
                verify_dropped_item_near_plane();
                verify_block_highlight_world_translation();
                verify_block_bloom();
                verify_world_viewport_handoff();
                verify_world_strips();
                verify_world_fragment_state();
                verify_world_raster_modes();
                verify_trajectory_raster_handoff();
                verify_player_model_raster_handoff(gpu_available);
                verify_world_path_blend();
                verify_player_tracer_handoff();
                verify_world_target_clear_values();
            }
            verify_shared_target_handoff();
            verify_window_clear_state();
            verify_window_clear_color_cache();
            verify_hud_default_draw_buffers();
            verify_hud_frame_raster_policy();
            verify_hud_scene_stencil_handoff();
            verify_bed_backdrop_raster_policy();
            verify_chat_window_raster_policy();
            verify_chat_scissor_handoff();
            verify_failed_cold_context(surface);
            verify_hud_viewport_handoff();
            verify_hud_sampler_handoff();
            verify_hud_font_atlas_first_use();
            verify_hud_immediate_text_cache();
            verify_hud_font_sampler_handoff();
            verify_hud_font_raster_policy();
            verify_hud_rounded_list_edge();
            verify_radar_translated_markers();
            verify_radar_window_raster();
            verify_window_arrow_raster();
        }
    } catch (const std::runtime_error& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
