#include <jni.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>

#include <cstdio>
#include <cstring>

#if defined(FIXTURE_lwjgl64) || defined(FIXTURE_lwjgl)
#include <opendrip/jvm.h>
#include <opendrip/bootstrap.h>
#include <imm.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include "../shared/wgl_surface.hpp"

namespace {

constexpr int width = 176;
constexpr int height = 64;
constexpr int hud_list_probe_width = width / 2;
constexpr int hud_list_probe_height = 17;
constexpr int tall_height = 224;
constexpr int radar_width = 240;
constexpr int warning_height = 288;
constexpr std::array<GLint, 4> clipped_radar_scissor{0, 0, 86, tall_height};
constexpr int panel_history_scissor_width = 800;
constexpr int panel_history_scissor_height = 600;
constexpr int inventory_top = tall_height / 2 + 60;
constexpr int inventory_height = 32;
constexpr int panel_background_gray = 13; // RGB 0.05 over the fixture's black host buffer.
constexpr std::size_t immediate_glyph_cycle = 16384;
constexpr std::array<jint, 6> empty_notice_icon_pixels{0, 0, 0, width, -1, 0};
constexpr char inventory_first_label[] = "HI";
constexpr char inventory_second_label[] = "WIDE ALERT";
enum class GraphicsMode { standard, inventory, panel_count, panel_history, panel_chrome, radar, fireball_warning,
                          trajectory, bed_labels, dropped_items, fixed_function, panel_history_scissor, panel_badge,
                          frame_timing };

WglSurface* surface = nullptr;
HANDLE timing_timer = nullptr;
std::array<int, 2> timing_size{1280, 720};
bool timing_full_scene = false;
jint visible_pixels = 0;
jint hud_background_run = 0;
jint notice_pixels = 0;
std::array<jint, 6> notice_icon_pixels = empty_notice_icon_pixels;
std::array<jint, height> hud_green_runs{};
std::array<jint, hud_list_probe_width * hud_list_probe_height> hud_list_coverage{};
jint module_pixels = 0;
jint module_left = width;
jint hud_rightmost = -2;
std::array<jint, 2> hud_green_bounds{-1, -1};
jint scene_pixels = 0;
jint header_pixels = 0;
jint fps_left = width;
jint unread_pixels = 0;
jint inventory_span = 0;
bool capture_inventory_pixels = false;
std::array<jint, width * inventory_height> inventory_pixels{};
jint panel_count_pixels = 0;
int panel_history_bottom = -1;
std::array<jint, 16> panel_history_pixels{};
jint panel_history_red_intensity = 0;
std::array<jint, 3> panel_history_scissor_pixels{};
std::array<jint, 10> panel_chrome_pixels{};
std::array<jint, 21> radar_pixels{};
std::array<GLint, 4> frame_scissor{};
std::array<GLint, 4> frame_viewport{};
bool fixture_panel_requested = false;
std::optional<std::array<GLint, 4>> next_hud_viewport;
std::array<GLsizei, 2> hud_viewport_size{};
std::array<GLboolean, 4> frame_color_mask{GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
std::array<jint, 4> warning_pixels{};
std::array<jint, 6> warning_list_pixels{};
std::array<jint, 10> bed_label_pixels{};
std::array<jint, 12> dropped_item_pixels{};
bool dropped_item_depth_write = false;
constexpr GLenum rasterizer_discard = 0x8c89;
bool expect_world_rasterizer_discard = false;
std::optional<double> dropped_terminal_clear;
constexpr std::array<GLint, 4> world_subviewport{60, 64, 24, 120};
bool inspect_world_subviewport = false;
GLuint world_read_framebuffer = 0;
struct WorldStencilProbe {
    using Function = void (APIENTRY*)(GLenum, GLenum, GLint, GLuint);
    using Mask = void (APIENTRY*)(GLenum, GLuint);
    using Operation = void (APIENTRY*)(GLenum, GLenum, GLenum, GLenum);
    using Faces = std::array<std::array<GLint, 7>, 2>;

    Function function;
    Mask mask;
    Operation operation;
    Faces host{}, expected{};
    GLint host_clear = 0;
    GLboolean host_enabled = GL_FALSE;

    static std::optional<WorldStencilProbe> begin() {
        const auto function = reinterpret_cast<Function>(
            reinterpret_cast<void*>(wglGetProcAddress("glStencilFuncSeparate")));
        const auto mask = reinterpret_cast<Mask>(
            reinterpret_cast<void*>(wglGetProcAddress("glStencilMaskSeparate")));
        const auto operation = reinterpret_cast<Operation>(
            reinterpret_cast<void*>(wglGetProcAddress("glStencilOpSeparate")));
        if (!function || !mask || !operation) {
            return std::nullopt;
        }
        WorldStencilProbe probe{function, mask, operation};
        probe.host = capture();
        probe.host_enabled = glIsEnabled(GL_STENCIL_TEST);
        glGetIntegerv(GL_STENCIL_CLEAR_VALUE, &probe.host_clear);
        return probe;
    }

    static Faces capture() {
        constexpr std::array<std::array<GLenum, 7>, 2> fields{{
            {GL_STENCIL_FUNC, GL_STENCIL_REF, GL_STENCIL_VALUE_MASK, GL_STENCIL_WRITEMASK,
             GL_STENCIL_FAIL, GL_STENCIL_PASS_DEPTH_FAIL, GL_STENCIL_PASS_DEPTH_PASS},
            {0x8800, 0x8ca3, 0x8ca4, 0x8ca5, 0x8801, 0x8802, 0x8803},
        }};
        Faces values{};
        for (std::size_t side = 0; side < fields.size(); ++side) {
            for (std::size_t field = 0; field < fields[side].size(); ++field) {
                glGetIntegerv(fields[side][field], &values[side][field]);
            }
        }
        return values;
    }

    void apply(const Faces& faces) const {
        for (std::size_t side = 0; side < faces.size(); ++side) {
            const GLenum face = side == 0 ? GL_FRONT : GL_BACK;
            const auto& [test, reference, compare_mask, write_mask, fail, depth_fail, pass] = faces[side];
            function(face, static_cast<GLenum>(test), reference, static_cast<GLuint>(compare_mask));
            mask(face, static_cast<GLuint>(write_mask));
            operation(face, static_cast<GLenum>(fail), static_cast<GLenum>(depth_fail), static_cast<GLenum>(pass));
        }
    }

    void restore() const {
        apply(host);
        glClearStencil(host_clear);
        (host_enabled ? glEnable : glDisable)(GL_STENCIL_TEST);
    }
};

struct WorldFramebufferProbe {
    using Bind = void (APIENTRY*)(GLenum, GLuint);
    using Delete = void (APIENTRY*)(GLsizei, const GLuint*);

    Bind bind;
    Delete remove;
    std::array<GLuint, 3> framebuffers{};
    std::array<GLuint, 6> textures{};
    GLint host_draw = 0, host_read = 0;
    GLdouble host_clear_depth = 1.0;
    GLboolean host_write = GL_FALSE, probe_write = GL_FALSE;
    std::optional<WorldStencilProbe> stencil{};

    void finish() const {
        bind(0x8ca9, static_cast<GLuint>(host_draw));
        bind(0x8ca8, static_cast<GLuint>(host_read));
        glClearDepth(host_clear_depth);
        glDepthMask(host_write);
        if (stencil) stencil->restore();
        remove(static_cast<GLsizei>(framebuffers.size()), framebuffers.data());
        glDeleteTextures(static_cast<GLsizei>(textures.size()), textures.data());
    }
};
std::optional<WorldFramebufferProbe> world_framebuffer_probe;

struct HudWindowProbe {
    static constexpr GLenum framebuffer_target = 0x8d40;
    static constexpr GLenum draw_target = 0x8ca9;
    static constexpr GLenum read_target = 0x8ca8;
    static constexpr GLenum draw_binding = 0x8ca6;
    static constexpr GLenum read_binding = 0x8caa;
    static constexpr GLenum color_attachment = 0x8ce0;
    static constexpr std::array<GLint, 4> sample_viewport{13, 7, 103, 41};
    static constexpr GLdouble sample_depth = 0.375;

    struct State {
        std::array<GLint, 4> viewport{};
        GLdouble clear_depth = 1.0;
        GLint draw = 0, read = 0;
    };

    WorldFramebufferProbe::Bind bind;
    WorldFramebufferProbe::Delete remove;
    std::array<GLuint, 2> framebuffers{};
    std::array<GLuint, 3> textures{};
    State host{};
    std::optional<State> forwarded{};
    std::optional<WorldStencilProbe> scene_stencil{};
    using StencilState = std::array<jint, 16>;
    StencilState seeded_stencil{}, forwarded_stencil{};

    static State capture() {
        State state;
        glGetIntegerv(GL_VIEWPORT, state.viewport.data());
        glGetDoublev(GL_DEPTH_CLEAR_VALUE, &state.clear_depth);
        glGetIntegerv(draw_binding, &state.draw);
        glGetIntegerv(read_binding, &state.read);
        return state;
    }

    void seed() {
        forwarded.reset();
        bind(draw_target, framebuffers[0]);
        bind(read_target, framebuffers[1]);
        glViewport(sample_viewport[0], sample_viewport[1], sample_viewport[2], sample_viewport[3]);
        glClearDepth(sample_depth);
        if (scene_stencil) {
            scene_stencil->apply(scene_stencil->expected);
            glClearStencil(0x56);
            glEnable(GL_STENCIL_TEST);
            seeded_stencil = capture_stencil();
        }
    }

    static StencilState capture_stencil() {
        StencilState state{glIsEnabled(GL_STENCIL_TEST)};
        glGetIntegerv(GL_STENCIL_CLEAR_VALUE, &state[1]);
        const auto faces = WorldStencilProbe::capture();
        auto fields = std::copy(faces[0].begin(), faces[0].end(), state.begin() + 2);
        std::copy(faces[1].begin(), faces[1].end(), fields);
        return state;
    }

    void observe() {
        forwarded = capture();
        if (scene_stencil) {
            forwarded_stencil = capture_stencil();
        }
    }

    void finish() const {
        bind(draw_target, static_cast<GLuint>(host.draw));
        bind(read_target, static_cast<GLuint>(host.read));
        glViewport(host.viewport[0], host.viewport[1], host.viewport[2], host.viewport[3]);
        glClearDepth(host.clear_depth);
        if (scene_stencil) scene_stencil->restore();
        remove(static_cast<GLsizei>(framebuffers.size()), framebuffers.data());
        glDeleteTextures(static_cast<GLsizei>(textures.size()), textures.data());
    }
};
std::optional<HudWindowProbe> hud_window_probe;

struct WorldTextureProbe {
    using Select = void (APIENTRY*)(GLenum);
    static constexpr GLenum texture0 = 0x84c0;
    static constexpr GLenum active_texture = 0x84e0;
    static constexpr int units = 8;
    using State = std::array<jint, 1 + 2 * units>;

    Select select;
    bool legacy;
    State host{};
    std::array<GLuint, units + 4> textures{};

    State capture() const {
        State result{};
        GLint active = texture0;
        glGetIntegerv(active_texture, &active);
        result[0] = active - static_cast<GLint>(texture0);
        for (int unit = 0; unit < units; ++unit) {
            select(texture0 + unit);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &result[1 + unit]);
            result[1 + units + unit] = legacy ? glIsEnabled(GL_TEXTURE_2D) : -1;
        }
        select(static_cast<GLenum>(active));
        return result;
    }

    void apply(const State& state) const {
        for (int unit = 0; unit < units; ++unit) {
            select(texture0 + unit);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(state[1 + unit]));
            if (legacy) {
                (state[1 + units + unit] ? glEnable : glDisable)(GL_TEXTURE_2D);
            }
        }
        select(texture0 + state[0]);
    }

    void finish() const {
        apply(host);
        glDeleteTextures(static_cast<GLsizei>(textures.size()), textures.data());
    }
};
std::optional<WorldTextureProbe> world_texture_probe;
struct DroppedItemAlphaProbe {
    GLboolean enabled;
    GLint comparison;
    GLfloat reference;
};
std::optional<DroppedItemAlphaProbe> dropped_item_alpha_probe;
bool inspect_glyph_winding = false;
constexpr GLenum glyph_blend_add = 0x8006;
constexpr GLenum glyph_blend_reverse_subtract = 0x800b;
GLenum expected_glyph_blend_equation = glyph_blend_add;
std::array<jint, 2> trajectory_pixels{};
jint trajectory_outside_viewport = 0;
std::array<jint, 2> player_tag_pixels{};
jint equipment_white_pixels = 0;
jint equipment_chain_pixels = 0;
constexpr std::array equipment_rgb{0x22b644, 0x00eabf, 0xa0a0a0, 0xa06540, 0x22ff44};
std::array<jint, equipment_rgb.size() + 1> equipment_color_pixels{};
using ScreenEquipmentPixels = std::array<GLubyte, width * warning_height * 4>;
std::optional<ScreenEquipmentPixels> screen_equipment_pixels;
std::array<ScreenEquipmentPixels, 2> screen_equipment_references{};
std::array<jint, 4> hud_scene_layer{};
constexpr GLubyte screen_overlay_gray = 64;
bool capture_screen_equipment = false;
bool gray_screen_background = false;
bool trajectory_swap_foreground = false;
jint associated_cyan_pixels = 0;
jint associated_bottom = warning_height;
bool inspect_trajectory_depth = false;
GLint expected_trajectory_depth_function = GL_LEQUAL;
std::optional<GLint> trajectory_cull_face;
constexpr GLfloat trajectory_offset_factor = 0.375f;
constexpr GLfloat trajectory_offset_units = 134217728.0f;
struct TrajectoryOffsetState {
    GLboolean enabled;
    GLfloat factor, units;
    GLint depth_function;
};
std::optional<TrajectoryOffsetState> trajectory_offset;
jint trajectory_depth_pixels = -1;
bool inspect_unread = false;
bool inspect_open_panel = false;
GraphicsMode graphics_mode = GraphicsMode::standard;
bool module3_forward_camera_transforms = false;
std::array<GLuint, 3> scene_textures{};

constexpr UINT fixture_window_message = WM_APP + 0x21;
constexpr LRESULT fixture_forwarded = 0x4f445250;
HWND input_window = nullptr;
HWND inactive_window = nullptr;
WNDPROC original_window_proc = nullptr;
unsigned forwarded_window_messages = 0;
unsigned forwarded_use_presses = 0;
unsigned forwarded_use_releases = 0;
std::array<jlong, 4> forwarded_binding{};
constexpr UINT module1_probe_key = VK_F9;
constexpr WORD module1_probe_scan = 0x43;
bool module1_key_injected = false;
bool trace_module1_keys = false;
std::array<jint, 16> module1_key_events{};
jsize module1_key_event_count = 0;
struct InjectedMouse {
    bool pressed = false;
    POINT origin{};
};
InjectedMouse left_mouse, right_mouse;
bool trace_module33_inputs = false;
std::array<jint, 9> module33_inputs{};
constexpr LPARAM module33_probe_position = 0x053f07fe;
bool trace_secondary_clicks = false;
DWORD secondary_down_callback_delay = 0;
std::array<jlong, 40> secondary_clicks{};
jsize secondary_click_fields = 0;

bool owned_window(HWND window) {
    DWORD process = 0;
    const DWORD thread = GetWindowThreadProcessId(window, &process);
    return thread == GetCurrentThreadId() && process == GetCurrentProcessId();
}

DWORD window_cloaked(HWND window) {
    const HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) {
        return 0;
    }
    using GetWindowAttribute = HRESULT(WINAPI*)(HWND, DWORD, PVOID, DWORD);
    const auto address = reinterpret_cast<void*>(GetProcAddress(dwm, "DwmGetWindowAttribute"));
    const auto get = reinterpret_cast<GetWindowAttribute>(address);
    DWORD cloaked = 0;
    if (get) {
        get(window, 14 /* DWMWA_CLOAKED */, &cloaked, sizeof(cloaked));
    }
    FreeLibrary(dwm);
    return cloaked;
}

// Windows normally denies SetForegroundWindow to a background process. Attach
// to the current foreground thread and temporarily disable the foreground
// lock so the offline window fixtures can run on an interactive desktop.
bool force_fixture_foreground(HWND window) {
    if (!window) {
        return false;
    }
    ShowWindow(window, SW_SHOW);
    const HWND previous = GetForegroundWindow();
    DWORD previous_thread = previous ? GetWindowThreadProcessId(previous, nullptr) : 0;
    if (!previous_thread) {
        // A console session can have no foreground window at all. Attach to
        // the shell thread so SetForegroundWindow has a thread input queue to
        // join instead of failing with no previous owner.
        if (const HWND shell = GetShellWindow()) previous_thread = GetWindowThreadProcessId(shell, nullptr);
        if (!previous_thread) previous_thread = GetWindowThreadProcessId(GetDesktopWindow(), nullptr);
    }
    const DWORD current_thread = GetCurrentThreadId();
    const bool attached = previous_thread && previous_thread != current_thread &&
        AttachThreadInput(current_thread, previous_thread, TRUE) != FALSE;
    UINT timeout = 0;
    const bool have_timeout = SystemParametersInfoW(SPI_GETFOREGROUNDLOCKTIMEOUT, 0, &timeout, 0) != FALSE;
    SystemParametersInfoW(SPI_SETFOREGROUNDLOCKTIMEOUT, 0, nullptr, SPIF_SENDCHANGE);
    BringWindowToTop(window);
    SetForegroundWindow(window);
    SetActiveWindow(window);
    SetFocus(window);
    const bool focused = GetForegroundWindow() == window;
    if (have_timeout) {
        SystemParametersInfoW(SPI_SETFOREGROUNDLOCKTIMEOUT, 0,
                              reinterpret_cast<void*>(static_cast<UINT_PTR>(timeout)), SPIF_SENDCHANGE);
    }
    if (attached) {
        AttachThreadInput(current_thread, previous_thread, FALSE);
    }
    if (!focused) {
        wchar_t thread_desktop[128]{};
        wchar_t input_desktop[128]{};
        wchar_t station_name[128]{};
        const HDESK thread_desk = GetThreadDesktop(GetCurrentThreadId());
        const HDESK open_desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
        if (thread_desk) {
            GetUserObjectInformationW(thread_desk, UOI_NAME, thread_desktop, sizeof(thread_desktop), nullptr);
        }
        if (open_desk) {
            GetUserObjectInformationW(open_desk, UOI_NAME, input_desktop, sizeof(input_desktop), nullptr);
            CloseDesktop(open_desk);
        }
        if (const auto station = GetProcessWindowStation()) {
            GetUserObjectInformationW(station, UOI_NAME, station_name, sizeof(station_name), nullptr);
        }
        HWND actual_foreground = GetForegroundWindow();
        wchar_t foreground_class[64]{};
        if (actual_foreground) GetClassNameW(actual_foreground, foreground_class, 64);
        std::fprintf(stderr,
                     "force_fixture_foreground failed window=%p actual=%p class=%ls attached=%d "
                     "thread_desktop=%ls input_desktop=%ls station=%ls last_error=%lu\n",
                     static_cast<void*>(window), static_cast<void*>(actual_foreground), foreground_class,
                     attached ? 1 : 0, thread_desktop, input_desktop, station_name, GetLastError());
    }
    return focused;
}

bool inject_module1_key(bool down) {
    if (down == module1_key_injected) {
        return !down;
    }
    if (down && (!owned_window(input_window) || GetForegroundWindow() != input_window ||
                 GetAsyncKeyState(module1_probe_key) < 0)) {
        return false;
    }
    INPUT key{};
    key.type = INPUT_KEYBOARD;
    key.ki.wScan = module1_probe_scan;
    key.ki.dwFlags = KEYEVENTF_SCANCODE | (down ? 0 : KEYEVENTF_KEYUP);
    if (SendInput(1, &key, sizeof(key)) != 1) {
        return false;
    }
    module1_key_injected = down;
    for (int attempt = 0; attempt < 50; ++attempt) {
        if ((GetAsyncKeyState(module1_probe_key) < 0) == down) {
            return true;
        }
        Sleep(1);
    }
    return false;
}

bool mouse_probe_failure(const char* stage, bool right, bool down, const POINT* target = nullptr) {
    const auto button = right ? VK_RBUTTON : VK_LBUTTON;
    POINT cursor{};
    GetCursorPos(&cursor);
    const HWND foreground = GetForegroundWindow();
    const HWND pointed = WindowFromPoint(target ? *target : cursor);
    RECT client{};
    RECT input_rect{};
    RECT pointed_rect{};
    GetClientRect(input_window, &client);
    GetWindowRect(input_window, &input_rect);
    GetWindowRect(pointed, &pointed_rect);
    wchar_t input_class[64]{};
    wchar_t pointed_class[64]{};
    wchar_t pointed_text[64]{};
    GetClassNameW(input_window, input_class, 64);
    GetClassNameW(pointed, pointed_class, 64);
    GetWindowTextW(pointed, pointed_text, 64);
    const auto input_style = GetWindowLongPtrW(input_window, GWL_STYLE);
    const auto input_exstyle = GetWindowLongPtrW(input_window, GWL_EXSTYLE);
    const HWND input_prev = GetWindow(input_window, GW_HWNDPREV);
    const HWND pointed_root = GetAncestor(pointed, GA_ROOT);
    DWORD pointed_process = 0;
    GetWindowThreadProcessId(pointed, &pointed_process);
    RECT prev_rect{};
    if (input_prev) GetWindowRect(input_prev, &prev_rect);
    wchar_t thread_desktop[128]{};
    wchar_t input_desktop[128]{};
    wchar_t station_name[128]{};
    const HDESK thread_desk = GetThreadDesktop(GetCurrentThreadId());
    const HDESK open_desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (thread_desk) GetUserObjectInformationW(thread_desk, UOI_NAME, thread_desktop, sizeof(thread_desktop), nullptr);
    if (open_desk) GetUserObjectInformationW(open_desk, UOI_NAME, input_desktop, sizeof(input_desktop), nullptr);
    if (const auto station = GetProcessWindowStation()) {
        GetUserObjectInformationW(station, UOI_NAME, station_name, sizeof(station_name), nullptr);
    }
    if (open_desk) CloseDesktop(open_desk);
    std::fprintf(stderr,
                 "inject_fixture_mouse stage=%s button=%s down=%d owned=%d foreground=%p input=%p "
                 "async=%d cursor=%ld,%ld target=%ld,%ld client=%ld,%ld input_rect=%ld,%ld,%ld,%ld "
                 "class=%ls style=%llx exstyle=%llx prev=%p prev_rect=%ld,%ld,%ld,%ld "
                 "visible=%d enabled=%d pointed=%p pointed_rect=%ld,%ld,%ld,%ld "
                 "pointed_class=%ls pointed_text=%ls pointed_root=%p pointed_pid=%lu "
                 "thread_desktop=%ls input_desktop=%ls station=%ls cloaked=%lu last_error=%lu\n",
                 stage, right ? "right" : "left", down ? 1 : 0, owned_window(input_window) ? 1 : 0,
                 static_cast<void*>(foreground), static_cast<void*>(input_window),
                 static_cast<int>(GetAsyncKeyState(button)), static_cast<long>(cursor.x),
                 static_cast<long>(cursor.y), static_cast<long>(target ? target->x : cursor.x),
                 static_cast<long>(target ? target->y : cursor.y), static_cast<long>(client.right),
                 static_cast<long>(client.bottom), static_cast<long>(input_rect.left),
                 static_cast<long>(input_rect.top), static_cast<long>(input_rect.right),
                 static_cast<long>(input_rect.bottom), input_class,
                 static_cast<unsigned long long>(input_style), static_cast<unsigned long long>(input_exstyle),
                 static_cast<void*>(input_prev), static_cast<long>(prev_rect.left),
                 static_cast<long>(prev_rect.top), static_cast<long>(prev_rect.right),
                 static_cast<long>(prev_rect.bottom),
                 IsWindowVisible(input_window) ? 1 : 0, IsWindowEnabled(input_window) ? 1 : 0,
                 static_cast<void*>(pointed), static_cast<long>(pointed_rect.left),
                 static_cast<long>(pointed_rect.top), static_cast<long>(pointed_rect.right),
                 static_cast<long>(pointed_rect.bottom), pointed_class, pointed_text,
                 static_cast<void*>(pointed_root), static_cast<unsigned long>(pointed_process),
                 thread_desktop, input_desktop, station_name,
                 static_cast<unsigned long>(window_cloaked(input_window)), GetLastError());
    return false;
}

bool inject_fixture_mouse(bool right, bool down) {
    auto& state = right ? right_mouse : left_mouse;
    const auto button = right ? VK_RBUTTON : VK_LBUTTON;
    if (down == state.pressed) {
        return !down;
    }
    if (down) {
        RECT area{};
        if (!owned_window(input_window)) {
            return mouse_probe_failure("owned", right, down);
        }
        if (GetForegroundWindow() != input_window) {
            return mouse_probe_failure("foreground", right, down);
        }
        if (GetAsyncKeyState(button) < 0) {
            return mouse_probe_failure("already-down", right, down);
        }
        if (!GetClientRect(input_window, &area) || !GetCursorPos(&state.origin)) {
            return mouse_probe_failure("geometry", right, down);
        }
        POINT center{area.right / 2, area.bottom / 2};
        if (!ClientToScreen(input_window, &center) || !SetCursorPos(center.x, center.y)) {
            return mouse_probe_failure("move-cursor", right, down);
        }
        if (GetForegroundWindow() != input_window) {
            SetCursorPos(state.origin.x, state.origin.y);
            return mouse_probe_failure("foreground-after-move", right, down);
        }
        if (WindowFromPoint(center) != input_window) {
            SetCursorPos(state.origin.x, state.origin.y);
            return mouse_probe_failure("window-at-point", right, down, &center);
        }
    }
    INPUT mouse{};
    mouse.type = INPUT_MOUSE;
    mouse.mi.dwFlags = right ? (down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP)
                             : (down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP);
    if (SendInput(1, &mouse, sizeof(mouse)) != 1) {
        if (down) {
            SetCursorPos(state.origin.x, state.origin.y);
        }
        return mouse_probe_failure("send-input", right, down);
    }
    state.pressed = down;
    if (!down) {
        POINT cursor{};
        if (GetCursorPos(&cursor) && WindowFromPoint(cursor) == input_window) {
            SetCursorPos(state.origin.x, state.origin.y);
        }
    }
    for (int attempt = 0; attempt < 50; ++attempt) {
        if ((GetAsyncKeyState(button) < 0) == down) {
            return true;
        }

        Sleep(1);
    }
    return mouse_probe_failure("async-state", right, down);
}

void record_module1_key(UINT message, WPARAM wparam, LPARAM lparam) {
    if (!trace_module1_keys || (message != WM_KEYDOWN && message != WM_KEYUP)) {
        return;
    }
    const auto scan = static_cast<UINT>((static_cast<ULONG_PTR>(lparam) >> 16) & 0xff);
    if (wparam == module1_probe_key && scan == module1_probe_scan) {
        return; // The physical F9 input has its actual scan code. The legacy route uses a fixed payload.
    }
    const auto key = wparam ? static_cast<UINT>(wparam) : MapVirtualKeyW(scan, MAPVK_VSC_TO_VK_EX);
    if (key != module1_probe_key && key != 'S' && key != VK_LSHIFT) {
        return;
    }
    if (module1_key_event_count < static_cast<jsize>(module1_key_events.size())) {
        const auto signed_key = static_cast<jint>(key);
        module1_key_events[module1_key_event_count++] = message == WM_KEYDOWN ? signed_key : -signed_key;
    }
}

bool measured_window_message(UINT message) {
    switch (message) {
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_CHAR:
        case WM_MOUSEWHEEL:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case fixture_window_message:
            return true;
        default:
            return false;
    }
}

void record_module33_input(UINT message, WPARAM wparam, LPARAM lparam) {
    if (!trace_module33_inputs) {
        return;
    }
    if (wparam == MK_LBUTTON && (message == WM_MOUSEMOVE || message == WM_LBUTTONDOWN || message == WM_LBUTTONUP)) {
        const auto edge = message == WM_MOUSEMOVE ? 0 : message == WM_LBUTTONDOWN ? 1 : 2;
        ++module33_inputs[edge];
        module33_inputs[3] = static_cast<jint>(lparam);
    }
    const bool released = message == WM_KEYUP || message == WM_SYSKEYUP;
    if (released || message == WM_KEYDOWN || message == WM_SYSKEYDOWN) {
        // IME can replace the virtual key on keydown and retain the inventory key's scan code.
        const auto scan = static_cast<UINT>((static_cast<ULONG_PTR>(lparam) >> 16) & 0xff);
        const bool inventory = wparam == 'E' || (wparam == VK_PROCESSKEY && scan != 0 &&
                               scan == MapVirtualKeyW('E', MAPVK_VK_TO_VSC));
        if (inventory || wparam == VK_ESCAPE) {
            ++module33_inputs[(inventory ? 4 : 6) + released];
        }
    }
}

void record_secondary_click(UINT message, WPARAM wparam, LPARAM lparam) {
    if (!trace_secondary_clicks || (message != WM_LBUTTONDOWN && message != WM_LBUTTONUP) ||
        secondary_click_fields + 5 > static_cast<jsize>(secondary_clicks.size())) {
        return;
    }
    POINT cursor{};
    GetCursorPos(&cursor);
    const auto packed = static_cast<uint32_t>(MAKELONG(static_cast<WORD>(cursor.x), static_cast<WORD>(cursor.y)));
    if (message == WM_LBUTTONDOWN && secondary_down_callback_delay) {
        Sleep(secondary_down_callback_delay);
    }
    LARGE_INTEGER counter{};
    LARGE_INTEGER frequency{};
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    const auto micros = (counter.QuadPart / frequency.QuadPart) * 1'000'000 +
                        (counter.QuadPart % frequency.QuadPart) * 1'000'000 / frequency.QuadPart;
    secondary_clicks[secondary_click_fields++] = message;
    secondary_clicks[secondary_click_fields++] = static_cast<jlong>(wparam);
    secondary_clicks[secondary_click_fields++] = lparam;
    secondary_clicks[secondary_click_fields++] = packed;
    secondary_clicks[secondary_click_fields++] = micros;
}

LRESULT CALLBACK fixture_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (window == input_window) {
        record_module33_input(message, wparam, lparam);
        record_secondary_click(message, wparam, lparam);
    }
    const bool module33_probe = trace_module33_inputs && message == WM_MOUSEMOVE && lparam == module33_probe_position;
    if (window == input_window && (measured_window_message(message) || module33_probe)) {
        ++forwarded_window_messages;
        record_module1_key(message, wparam, lparam);
        if (message == WM_RBUTTONDOWN) {
            ++forwarded_use_presses;
        } else if (message == WM_RBUTTONUP) {
            ++forwarded_use_releases;
        }
        if ((message == WM_KEYDOWN || message == WM_KEYUP) && (wparam == VK_SPACE || wparam == 0)) {
            ++forwarded_binding[message == WM_KEYUP];
            forwarded_binding[2] = static_cast<jlong>(wparam);
            forwarded_binding[3] = lparam;
        }
        return fixture_forwarded;
    }
    return CallWindowProcW(original_window_proc, window, message, wparam, lparam);
}

bool prepare_window_messages() {
    if (!surface || input_window) {
        return false;
    }
    const HWND window = WindowFromDC(wglGetCurrentDC());
    if (!owned_window(window)) {
        return false;
    }
    const HWND alternate = CreateWindowExW(0, L"STATIC", L"OpenDrip input fixture", WS_POPUP,
                                           200, 0, 120, 80, nullptr, nullptr,
                                           GetModuleHandleW(nullptr), nullptr);
    if (!alternate) {
        return false;
    }
    const auto original = GetWindowLongPtrW(window, GWLP_WNDPROC);
    if (!original) {
        DestroyWindow(alternate);
        return false;
    }
    input_window = window;
    original_window_proc = reinterpret_cast<WNDPROC>(original);
    const auto previous = SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(fixture_window_proc));
    if (!previous) {
        input_window = nullptr;
        original_window_proc = nullptr;
        DestroyWindow(alternate);
        return false;
    }
    inactive_window = alternate;
    return true;
}

void release_window_messages() {
    if (owned_window(input_window) &&
        GetWindowLongPtrW(input_window, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(fixture_window_proc)) {
        SetWindowLongPtrW(input_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(original_window_proc));
    }
    if (owned_window(inactive_window)) {
        DestroyWindow(inactive_window);
    }
    inactive_window = nullptr;
}

template<class Function>
Function client_function(HMODULE dll, const char* name) {
    const auto address = GetProcAddress(dll, name);
    Function function;
    static_assert(sizeof(function) == sizeof(address));
    std::memcpy(&function, &address, sizeof(function));
    return function;
}

struct ClientApi {
    decltype(&opendrip_jvm_start) start = nullptr;
    decltype(&opendrip_jvm_set_brightness) brightness = nullptr;
    decltype(&opendrip_jvm_set_hud) hud = nullptr;
    decltype(&opendrip_jvm_set_hud_settings) hud_settings = nullptr;
    decltype(&opendrip_jvm_set_hud_header) hud_header = nullptr;
    decltype(&opendrip_jvm_set_hud_unread) hud_unread = nullptr;
    decltype(&opendrip_jvm_set_hud_panel_settings) hud_panel_settings = nullptr;
    decltype(&opendrip_jvm_set_hud_panel_count) hud_panel_count = nullptr;
    decltype(&opendrip_jvm_set_hud_panel_border_state) hud_panel_border = nullptr;
    decltype(&opendrip_jvm_set_hud_panel_inbox) hud_panel_inbox = nullptr;
    decltype(&opendrip_jvm_enqueue_hud_panel_slot) enqueue_hud_panel_slot = nullptr;
    decltype(&opendrip_jvm_set_hud_panel_outbound) hud_panel_outbound = nullptr;
    decltype(&opendrip_jvm_set_hud_panel_input_bytes) hud_panel_input_bytes = nullptr;
    decltype(&opendrip_jvm_take_hud_panel_outbound_slot) take_hud_panel_outbound_slot = nullptr;
    decltype(&opendrip_jvm_post_hud_panel_record) post_hud_panel_record = nullptr;
    decltype(&opendrip_jvm_clear_hud_panel_records) clear_hud_panel_records = nullptr;
    decltype(&opendrip_jvm_dismiss_hud_panel) dismiss_hud_panel = nullptr;
    decltype(&opendrip_jvm_scroll_hud_panel) scroll_hud_panel = nullptr;
    decltype(&opendrip_jvm_set_hud_panel_text_scale) set_hud_panel_text_scale = nullptr;
    decltype(&opendrip_jvm_set_hud_panel_hotkey) hud_panel_hotkey = nullptr;
    decltype(&opendrip_jvm_edit_hud_panel) edit_hud_panel = nullptr;
    decltype(&opendrip_jvm_insert_hud_panel_text) insert_hud_panel = nullptr;
    decltype(&opendrip_jvm_copy_hud_panel_selection) copy_hud_panel = nullptr;
    decltype(&opendrip_jvm_take_hud_panel_submission) take_hud_panel = nullptr;
    decltype(&opendrip_jvm_set_hud_inventory_hint) hud_inventory_hint = nullptr;
    decltype(&opendrip_jvm_watch_hud_inventory) hud_inventory_watch = nullptr;
    decltype(&opendrip_jvm_set_hud_radar) hud_radar = nullptr;
    decltype(&opendrip_jvm_set_hud_radar_policy) hud_radar_policy = nullptr;
    decltype(&opendrip_jvm_set_hud_radar_roster) hud_radar_roster = nullptr;
    decltype(&opendrip_jvm_set_hud_radar_roster_name) hud_radar_roster_name = nullptr;
    decltype(&opendrip_jvm_set_hud_player_exclusions) hud_player_exclusions = nullptr;
    decltype(&opendrip_jvm_set_hud_fireball_warning) fireball_warning = nullptr;
    decltype(&opendrip_jvm_set_hud_bed_labels) bed_labels = nullptr;
    decltype(&opendrip_jvm_set_dropped_items) dropped_items = nullptr;
    decltype(&opendrip_jvm_set_block_highlights) block_highlights = nullptr;
    decltype(&opendrip_jvm_set_trajectory) trajectory = nullptr;
    decltype(&opendrip_jvm_set_trajectory_palette) trajectory_palette = nullptr;
    decltype(&opendrip_jvm_set_associated_marker) associated_marker = nullptr;
    decltype(&opendrip_jvm_set_tracked_association) tracked_association = nullptr;
    decltype(&opendrip_jvm_set_tracked_association_turn) tracked_association_turn = nullptr;
    decltype(&opendrip_jvm_set_view_override) view_override = nullptr;
    decltype(&opendrip_jvm_set_view_distance) view_distance = nullptr;
    decltype(&opendrip_jvm_set_secondary_association) secondary_association = nullptr;
    decltype(&opendrip_jvm_set_secondary_window_actions) secondary_window_actions = nullptr;
    decltype(&opendrip_jvm_set_blocking_axe) blocking_axe = nullptr;
    decltype(&opendrip_jvm_set_blocking_axe_buckets) blocking_axe_buckets = nullptr;
    decltype(&opendrip_jvm_set_blocking_axe_selection) blocking_axe_selection = nullptr;
    decltype(&opendrip_jvm_set_blocking_axe_hold) blocking_axe_hold = nullptr;
    decltype(&opendrip_jvm_set_mushroom_stew) mushroom_stew = nullptr;
    decltype(&opendrip_jvm_set_module26) set_module26 = nullptr;
    decltype(&opendrip_jvm_set_offhand_totem) offhand_totem = nullptr;
    decltype(&opendrip_jvm_set_module39) module39 = nullptr;
    decltype(&opendrip_jvm_set_player_skeleton) player_skeleton = nullptr;
    decltype(&opendrip_jvm_set_player_skeleton_v2) player_skeleton_v2 = nullptr;
    decltype(&opendrip_jvm_set_player_boxes) player_boxes = nullptr;
    decltype(&opendrip_jvm_set_player_model) player_model = nullptr;
    decltype(&opendrip_jvm_set_player_tags) player_tags = nullptr;
    decltype(&opendrip_jvm_set_player_tag_equipment) player_tag_equipment = nullptr;
    decltype(&opendrip_jvm_set_player_tag_equipment_v2) player_tag_equipment_v2 = nullptr;
    decltype(&opendrip_jvm_set_player_screen_equipment) player_screen_equipment = nullptr;
    decltype(&opendrip_jvm_set_player_screen_overlay) player_screen_overlay = nullptr;
    decltype(&opendrip_jvm_set_player_screen_overlay_v2) player_screen_overlay_v2 = nullptr;
    decltype(&opendrip_jvm_set_position_trail) position_trail = nullptr;
    decltype(&opendrip_jvm_set_position_trail_policy) position_trail_policy = nullptr;
    decltype(&opendrip_jvm_set_test_position_trail_active) test_position_trail_active = nullptr;
    decltype(&opendrip_jvm_set_test_block_in_reason_one) test_block_in_reason_one = nullptr;
    decltype(&opendrip_jvm_set_backtrack) set_backtrack = nullptr;
    decltype(&opendrip_jvm_set_lag_range) set_lag_range = nullptr;
    decltype(&opendrip_jvm_query_native_read) query_native_read = nullptr;
    decltype(&opendrip_jvm_query_native_write) query_native_write = nullptr;
    decltype(&opendrip_jvm_set_test_write_delay) set_test_write_delay = nullptr;
    decltype(&opendrip_jvm_set_reach_range) set_reach_range = nullptr;
    decltype(&opendrip_jvm_get_reach_range) get_reach_range = nullptr;
    decltype(&opendrip_jvm_set_reach_history) set_reach_history = nullptr;
    decltype(&opendrip_jvm_set_reach_hit) set_reach_hit = nullptr;
    decltype(&opendrip_jvm_set_fast_break) set_fast_break = nullptr;
    decltype(&opendrip_jvm_set_fast_place) set_fast_place = nullptr;
    decltype(&opendrip_jvm_set_module28) set_module28 = nullptr;
    decltype(&opendrip_jvm_set_module3) set_module3 = nullptr;
    decltype(&opendrip_jvm_set_module13) set_module13 = nullptr;
    decltype(&opendrip_jvm_set_module14) set_module14 = nullptr;
    decltype(&opendrip_jvm_set_module1) set_module1 = nullptr;
    decltype(&opendrip_jvm_set_module7) set_module7 = nullptr;
    decltype(&opendrip_jvm_set_module33_refill) set_module33_refill = nullptr;
    decltype(&opendrip_jvm_set_module34) set_module34 = nullptr;
    decltype(&opendrip_jvm_set_module15_transfer) set_module15_transfer = nullptr;
    decltype(&opendrip_jvm_set_module35) set_module35 = nullptr;
    decltype(&opendrip_jvm_set_module36) set_module36 = nullptr;
    decltype(&opendrip_jvm_set_module37) set_module37 = nullptr;
    decltype(&opendrip_jvm_set_module38) set_module38 = nullptr;
    decltype(&opendrip_jvm_set_module38_attack_time) set_secondary_activity_time = nullptr;
    decltype(&opendrip_jvm_set_module44) set_module44 = nullptr;
    decltype(&opendrip_jvm_set_hud_list) hud_list = nullptr;
    decltype(&opendrip_jvm_set_hud_list_catalog) hud_list_catalog = nullptr;
    decltype(&opendrip_jvm_set_hud_list_live) hud_list_live = nullptr;
    decltype(&opendrip_jvm_set_hud_module_key) hud_module_key = nullptr;
    decltype(&opendrip_jvm_set_misplace) set_misplace = nullptr;
    decltype(&opendrip_jvm_post_notice) notice = nullptr;
    decltype(&opendrip_jvm_set_hud_status) hud_status = nullptr;
    decltype(&opendrip_jvm_get_self_status) self_status = nullptr;
    decltype(&opendrip_jvm_debug_command) debug_command = nullptr;
    decltype(&opendrip_jvm_post_module_change) module_change = nullptr;
    decltype(&opendrip_jvm_stop) stop = nullptr;
};

ClientApi client;
HMODULE client_library = nullptr;

bool has_gl_extension(const char* extension) {
    using GetStringi = const GLubyte* (APIENTRY*)(GLenum, GLuint);
    const auto address = wglGetProcAddress("glGetStringi");
    const auto number = reinterpret_cast<intptr_t>(address);
    if (number >= -1 && number <= 3) {
        return false;
    }
    GetStringi get_string;
    static_assert(sizeof(get_string) == sizeof(address));
    std::memcpy(&get_string, &address, sizeof(get_string));
    GLint count = 0;
    glGetIntegerv(0x821d, &count); // GL_NUM_EXTENSIONS
    for (GLint index = 0; index < count; ++index) {
        const auto* name = reinterpret_cast<const char*>(get_string(GL_EXTENSIONS, static_cast<GLuint>(index)));
        if (name && std::strcmp(name, extension) == 0) {
            return true;
        }
    }
    return false;
}

struct PanelHistoryScissorProbe {
    using SetBox = void (APIENTRY*)(GLuint, const GLint*);
    using Disable = void (APIENTRY*)(GLenum, GLuint);
    using GetBox = void (APIENTRY*)(GLenum, GLuint, GLint*);
    using IsEnabled = GLboolean (APIENTRY*)(GLenum, GLuint);

    void initialize() {
        GLint major = 0, minor = 0;
        glGetIntegerv(0x821b, &major);
        glGetIntegerv(0x821c, &minor);
        supported = major > 4 || (major == 4 && minor >= 1) || has_gl_extension("GL_ARB_viewport_array");
        if (supported) {
            set_box = reinterpret_cast<SetBox>(reinterpret_cast<void*>(wglGetProcAddress("glScissorIndexedv")));
            disable = reinterpret_cast<Disable>(reinterpret_cast<void*>(wglGetProcAddress("glDisablei")));
            get_box = reinterpret_cast<GetBox>(reinterpret_cast<void*>(wglGetProcAddress("glGetIntegeri_v")));
            is_enabled = reinterpret_cast<IsEnabled>(reinterpret_cast<void*>(wglGetProcAddress("glIsEnabledi")));
        }
    }

    void seed() const {
        if (supported && set_box && disable) {
            set_box(1, expected.data());
            disable(GL_SCISSOR_TEST, 1);
        }
    }

    bool matches(bool enabled, const std::array<GLint, 4>& primary) const {
        if (!supported) {
            return true;
        }
        if (!set_box || !disable || !get_box || !is_enabled) {
            return false;
        }
        std::array<GLint, 4> actual{};
        get_box(GL_SCISSOR_BOX, 1, actual.data());
        return actual == (enabled ? expected : primary) && !is_enabled(GL_SCISSOR_TEST, 1);
    }

    static constexpr std::array<GLint, 4> expected{5, 6, 17, 23};
    bool supported = false;
    SetBox set_box = nullptr;
    Disable disable = nullptr;
    GetBox get_box = nullptr;
    IsEnabled is_enabled = nullptr;
};

PanelHistoryScissorProbe panel_history_scissor_probe;

bool may_draw_panel_scissor() {
    return fixture_panel_requested || graphics_mode == GraphicsMode::panel_history ||
           graphics_mode == GraphicsMode::panel_history_scissor || graphics_mode == GraphicsMode::panel_chrome;
}

void inspect_inventory_buffer() {
    std::array<GLubyte, width * tall_height * 4> pixels{};
    glReadPixels(0, 0, width, tall_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (glGetError() != GL_NO_ERROR) {
        inventory_span = -1;
        inventory_pixels.fill(-1);
        return;
    }
    if (capture_inventory_pixels) {
        for (int y = 0; y < inventory_height; ++y) {
            for (int x = 0; x < width; ++x) {
                const auto* pixel = &pixels[(x + (tall_height - 1 - inventory_top - y) * width) * 4];
                inventory_pixels[x + y * width] = (pixel[0] << 16) | (pixel[1] << 8) | pixel[2];
            }
        }
        return;
    }
    int left = width;
    int right = -1;
    for (int y = 0; y < tall_height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto* pixel = &pixels[(x + y * width) * 4];
            if (pixel[1] || pixel[2]) {
                inventory_span = -1;
                return;
            }
            if (pixel[0]) {
                const int screen_y = tall_height - y - 1;
                if (screen_y < inventory_top || screen_y >= inventory_top + inventory_height) {
                    inventory_span = -1;
                    return;
                }
                left = std::min(left, x);
                right = std::max(right, x);
            }
        }
    }
    const int center_error = left + right - (width - 1);
    inventory_span = (right >= left && (center_error < -8 || center_error > 8))
        ? -1 : std::max(0, right - left + 1);
}

void inspect_panel_count_buffer() {
    std::array<GLubyte, width * tall_height * 4> pixels{};
    glReadPixels(0, 0, width, tall_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (glGetError() != GL_NO_ERROR) {
        panel_count_pixels = -1;
        return;
    }
    panel_count_pixels = 0;
    int rightmost_text = -1;
    int leftmost_marker = width;
    for (int screen_y = 18; screen_y <= 44; ++screen_y) {
        const int y = tall_height - screen_y - 1;
        for (int x = width / 2; x < width - 12; ++x) {
            const auto* pixel = &pixels[(x + y * width) * 4];
            if (std::max({pixel[0], pixel[1], pixel[2]}) <= panel_background_gray) {
                continue;
            }
            if (pixel[1] > pixel[0] && pixel[1] > pixel[2]) {
                leftmost_marker = std::min(leftmost_marker, x);
                panel_count_pixels |= 1;
            } else if (pixel[0] == pixel[1] && pixel[0] == pixel[2]) {
                rightmost_text = std::max(rightmost_text, x);
                panel_count_pixels |= 2;
            } else {
                panel_count_pixels = -1;
                return;
            }
        }
    }
    if (rightmost_text >= leftmost_marker) {
        panel_count_pixels = -1;
    }
}

void measure_panel_history_clip(float text_scale) {
    constexpr float line_height_ratio = 155.0f / 128.0f;
    const float line_height = 16.0f * text_scale * line_height_ratio;
    // Scissor at half resolution, measured from the top of the fixture after compositing.
    const float clip_bottom = tall_height - 30.0f - line_height;
    panel_history_bottom = 2 * static_cast<int>(std::floor(clip_bottom / 2.0f));
}

void inspect_panel_history_buffer() {
    panel_history_red_intensity = -1;
    std::array<GLubyte, width * tall_height * 4> pixels{};
    glReadPixels(0, 0, width, tall_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (glGetError() != GL_NO_ERROR || panel_history_bottom < 0) {
        panel_history_pixels.fill(-1);
        return;
    }
    constexpr int left = 20;
    constexpr int top = tall_height - 200;
    constexpr int badge_top = tall_height - 40;
    int red = 0;
    int red_intensity = 0;
    int cyan = 0;
    int gray_bands = 0;
    int caption_pixels = 0;
    int first = tall_height;
    int last = 0;
    int badge = 0;
    int cyan_left = width;
    int cyan_right = 0;
    int cyan_top = tall_height;
    int cyan_bottom = 0;
    int cyan_split_rows = 0;
    int cyan_tint_pixels = 0;
    std::array<int, tall_height> cyan_row_left{};
    int body_left = width;
    bool previous_body_row = false;
    for (int screen_y = 0; screen_y < tall_height; ++screen_y) {
        const int y = tall_height - screen_y - 1;
        int gray = 0;
        int centered_gray = 0;
        int previous_cyan_x = -1;
        bool split_cyan_row = false;
        bool body_row = false;
        for (int x = 0; x < width; ++x) {
            const auto* pixel = &pixels[(x + y * width) * 4];
            if (std::max({pixel[0], pixel[1], pixel[2]}) <= panel_background_gray) {
                continue;
            }
            const bool is_red = pixel[0] > pixel[1] + 16 && pixel[0] > pixel[2] + 16;
            const bool is_cyan = pixel[1] > pixel[0] + 16 && pixel[2] > pixel[0] + 16;
            if (screen_y >= badge_top && x < width / 2 && is_cyan) {
                ++badge;
                continue;
            }
            if (x < left || screen_y < top || screen_y >= panel_history_bottom) {
                if (is_red || is_cyan) {
                    panel_history_pixels.fill(-1);
                    return;
                }
                continue;
            }
            // The rounded composer's border can cover the last pixel of the history clip.
            if (screen_y == panel_history_bottom - 1 && !is_red && !is_cyan) {
                continue;
            }
            first = std::min(first, screen_y);
            last = std::max(last, screen_y);
            red += is_red;
            red_intensity += std::max(0, pixel[0] - std::max(pixel[1], pixel[2]));
            cyan += is_cyan;
            if (is_cyan) {
                if (previous_cyan_x < 0) {
                    cyan_row_left[screen_y] = x;
                } else if (x > previous_cyan_x + 1) {
                    split_cyan_row = true;
                }
                previous_cyan_x = x;
                cyan_left = std::min(cyan_left, x);
                cyan_right = std::max(cyan_right, x);
                cyan_top = std::min(cyan_top, screen_y);
                cyan_bottom = std::max(cyan_bottom, screen_y);
                const int green_delta = pixel[1] - pixel[0];
                const int blue_delta = pixel[2] - pixel[0];
                // The marker probe's title color has a 216:120 ratio after subtracting red.
                cyan_tint_pixels += std::abs(5 * green_delta - 9 * blue_delta) <= 12;
            }
            if (pixel[0] == pixel[1] && pixel[0] == pixel[2]) {
                ++gray;
                if (x < 110) {
                    body_row = true;
                    body_left = std::min(body_left, x);
                }
                centered_gray += x >= 130 && pixel[0] <= 160;
            }
        }
        if (gray >= width - left - 4) {
            panel_history_pixels.fill(-1);
            return;
        }
        // The fixture's cyan title begins the short record below the caption.
        if (!body_row && !cyan) {
            caption_pixels += centered_gray;
        }
        gray_bands += body_row && !previous_body_row;
        previous_body_row = body_row;
        cyan_split_rows += split_cyan_row;
    }
    const int cyan_middle = (cyan_top + cyan_bottom) / 2;
    panel_history_red_intensity = red_intensity;
    panel_history_pixels = {red, cyan, gray_bands, cyan ? caption_pixels : 0,
                            first == tall_height ? 0 : first, last, badge,
                            cyan ? cyan_left : 0, cyan ? cyan_top : 0,
                            cyan ? cyan_right - cyan_left + 1 : 0,
                            cyan ? cyan_bottom - cyan_top + 1 : 0, cyan_split_rows,
                            cyan ? cyan_row_left[cyan_top] : 0, cyan ? cyan_row_left[cyan_middle] : 0,
                            cyan_tint_pixels, body_left == width ? 0 : body_left};
}

void inspect_panel_history_scissor_buffer() {
    std::array<std::array<GLubyte, 4>, 3> pixels{};
    glReadPixels(31, 518, 1, static_cast<GLsizei>(pixels.size()), GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    constexpr int header_height = 32;
    std::array<std::array<GLubyte, 4>, width * header_height> header{};
    glReadPixels(0, panel_history_scissor_height - header_height, width, header_height,
                 GL_RGBA, GL_UNSIGNED_BYTE, header.data());
    std::array<GLint, 4> primary{};
    glGetIntegerv(GL_SCISSOR_BOX, primary.data());
    if (!panel_history_scissor_probe.matches(glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE, primary) ||
        glGetError() != GL_NO_ERROR) {
        panel_history_scissor_pixels.fill(-1);
        header_pixels = -1;
        return;
    }
    header_pixels = static_cast<jint>(std::count_if(header.begin(), header.end(), [](const auto& pixel) {
        return pixel[1] > pixel[0] + 24 && pixel[1] > pixel[2] + 24;
    }));
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        const auto& pixel = pixels[i];
        panel_history_scissor_pixels[i] = (pixel[0] << 16) | (pixel[1] << 8) | pixel[2];
    }
}

void inspect_panel_chrome_buffer() {
    std::array<GLubyte, width * tall_height * 4> pixels{};
    glReadPixels(0, 0, width, tall_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (glGetError() != GL_NO_ERROR) {
        panel_chrome_pixels.fill(-1);
        return;
    }
    const auto pixel_at = [&](int x, int y) {
        return &pixels[(x + (tall_height - y - 1) * width) * 4];
    };
    const auto edge_colors = [&](int left, int top, int right, int bottom) {
        int colors = 0;
        for (int y = top; y < bottom; ++y) {
            for (int x = left; x < right; ++x) {
                const auto* pixel = pixel_at(x, y);
                if (pixel[0] == pixel[1] && pixel[0] == pixel[2] && pixel[0] > panel_background_gray) {
                    colors |= 1;
                } else if (pixel[1] > pixel[0] + 8 && pixel[1] > pixel[2] + 8) {
                    colors |= 2;
                } else if (pixel[0] > pixel[1] + 8 && pixel[0] > pixel[2] + 8) {
                    colors |= 4;
                }
            }
        }
        return colors;
    };
    int body = 0;
    for (int y = 24; y < 176; ++y) {
        for (int x = 24; x < width - 4; ++x) {
            const auto* pixel = pixel_at(x, y);
            body += pixel[1] > pixel[0] + 16 && pixel[2] > pixel[0] + 16;
        }
    }
    int footer = 0;
    int caret = -1;
    for (int x = 25; x < width - 4; ++x) {
        int column = 0;
        for (int y = 182; y < 204; ++y) {
            const auto* pixel = pixel_at(x, y);
            const bool lit = pixel[0] == pixel[1] && pixel[0] == pixel[2] && pixel[0] > 95;
            footer += lit;
            column += lit;
        }
        if (column >= 14) {
            caret = x;
        }
    }
    int status_red = 0, status_green = 0, text_shadow = 0;
    constexpr int outline_peak = 153 + panel_background_gray; // A 0.6 color channel over the panel fill.
    for (int y = 179; y < 202; ++y) {
        for (int x = 25; x < 43; ++x) {
            const auto* pixel = pixel_at(x, y);
            status_red += pixel[0] > outline_peak && pixel[0] > std::max(pixel[1], pixel[2]) + 64;
            status_green += pixel[1] > outline_peak && pixel[1] > std::max(pixel[0], pixel[2]) + 64;
        }
        // The right end of this row gives the fill behind the placeholder and short draft.
        const auto fill = pixel_at(width - 8, y)[0];
        for (int x = 60; x < 136; ++x) {
            const auto* pixel = pixel_at(x, y);
            text_shadow += pixel[0] == pixel[1] && pixel[0] == pixel[2] && pixel[0] + 2 < fill;
        }
    }
    panel_chrome_pixels = {
        edge_colors(6, 56, 14, 152), edge_colors(40, 10, 140, 18), edge_colors(40, 210, 140, 218),
        body, footer, caret + 1, pixel_at(70, 94)[0], status_red, status_green, text_shadow,
    };
}

std::array<jint, 5> read_fixture_blend() {
    constexpr std::array<GLenum, 4> factors{0x80c9, 0x80c8, 0x80cb, 0x80ca};
    std::array<jint, 5> blend{glIsEnabled(GL_BLEND)};
    for (std::size_t i = 0; i < factors.size(); ++i) {
        glGetIntegerv(factors[i], &blend[i + 1]);
    }
    return blend;
}

std::array<jint, 5> swap_blend{GL_TRUE, GL_SRC_ALPHA, GL_DST_COLOR, GL_SRC_ALPHA, GL_DST_COLOR};
std::array<jint, equipment_rgb.size() + 2> world_equipment_before_swap{};
struct SwapRasterState {
    GLboolean depth_test;
    GLint depth_function;
    GLboolean depth_write;
    GLboolean cull;
};
SwapRasterState swap_raster{};

enum class HudSwapExit { skipped, small, completed, unexpected };
struct SwapTextureSelection {
    WorldTextureProbe::Select select;
    GLenum previous;
};
std::optional<SwapTextureSelection> swap_texture_selection;
HudSwapExit hud_swap_exit = HudSwapExit::skipped;

void observe_hud_swap_exit() {
    hud_swap_exit = HudSwapExit::skipped;
    if (!swap_texture_selection) {
        return;
    }
    constexpr auto texture0 = WorldTextureProbe::texture0;
    GLint unit = 0;
    glGetIntegerv(WorldTextureProbe::active_texture, &unit);
    const auto probe = *swap_texture_selection;
    swap_texture_selection.reset();
    switch (unit) {
        case texture0:
            hud_swap_exit = HudSwapExit::completed;
            break;
        case texture0 + 3:
            probe.select(probe.previous);
            break;
        case texture0 + 4:
            hud_swap_exit = HudSwapExit::small;
            break;
        default:
            hud_swap_exit = HudSwapExit::unexpected;
            break;
    }
}

bool window_blend_matches(const std::array<jint, 5>& actual) {
    constexpr std::array<jint, 5> terminal{GL_TRUE, GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA};
    if (hud_swap_exit == HudSwapExit::completed) {
        return actual == terminal;
    }
    return hud_swap_exit != HudSwapExit::unexpected && actual == swap_blend;
}

bool window_bindings_match() {
    constexpr GLenum draw_framebuffer_binding = 0x8ca6;
    GLint framebuffer = -1, draw_buffer = 0;
    std::array<GLboolean, 4> color_mask{};
    glGetIntegerv(draw_framebuffer_binding, &framebuffer);
    glGetIntegerv(GL_DRAW_BUFFER, &draw_buffer);
    glGetBooleanv(GL_COLOR_WRITEMASK, color_mask.data());
    return framebuffer == 0 && draw_buffer == GL_FRONT_AND_BACK && window_blend_matches(read_fixture_blend()) &&
           color_mask == frame_color_mask;
}

void inspect_radar_buffer() {
    if (!window_bindings_match()) {
        radar_pixels.fill(-1);
        return;
    }

    std::array<GLubyte, radar_width * tall_height * 4> pixels{};
    glReadPixels(0, 0, radar_width, tall_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (glGetError() != GL_NO_ERROR) {
        radar_pixels.fill(-1);
        return;
    }
    const auto pixel_at = [&](int x, int y) {
        return &pixels[(x + (tall_height - 1 - y) * radar_width) * 4];
    };
    radar_pixels = {};
    radar_pixels[1] = pixel_at(10, 10)[0];
    radar_pixels[2] = pixel_at(30, 30)[0];
    const auto rgb_at = [&](int x, int y) {
        const auto* pixel = pixel_at(x, y);
        return (pixel[0] << 16) | (pixel[1] << 8) | pixel[2];
    };
    radar_pixels[16] = rgb_at(60, 85);
    radar_pixels[17] = rgb_at(110, 55);
    radar_pixels[18] = pixel_at(10, 45)[0];
    radar_pixels[19] = rgb_at(111, 86);
    for (int y = 83; y <= 86; ++y) {
        radar_pixels[3] = std::max(radar_pixels[3], static_cast<jint>(pixel_at(48, y)[0]));
        radar_pixels[20] = std::max(radar_pixels[20], static_cast<jint>(pixel_at(148, y)[0]));
    }
    for (int y = 0; y < tall_height; ++y) {
        for (int x = 0; x < radar_width; ++x) {
            const auto* pixel = pixel_at(x, y);
            if (pixel[0] || pixel[1] || pixel[2]) {
                ++radar_pixels[0];
            }
            // Record marker centroids by their dominant RGB channels.
            const auto color = (pixel[0] > 160 ? 1 : 0) | (pixel[1] > 160 ? 2 : 0) | (pixel[2] > 160 ? 4 : 0);
            size_t marker;
            switch (color) {
                case 2: marker = 4; break;  // Self, from the green HUD accent.
                case 1: marker = 7; break;  // Other players, red.
                case 3: marker = 10; break; // Other entities, yellow.
                case 4: marker = 13; break; // Fireballs, blue.
                default: continue;
            }
            ++radar_pixels[marker];
            radar_pixels[marker + 1] += x;
            radar_pixels[marker + 2] += y;
        }
    }
    for (size_t marker = 4; marker < 16; marker += 3) {
        if (const auto count = radar_pixels[marker]) {
            radar_pixels[marker + 1] /= count;
            radar_pixels[marker + 2] /= count;
        }
    }
}

void inspect_warning_buffer() {
    // This x coordinate lies between the 14-point Flight label and its detail.
    // With the neutral sweep, the warning name still has a larger red excess than the detail.
    constexpr int name_detail_boundary = 126;
    warning_list_pixels.fill(-1);
    if (!window_bindings_match()) {
        warning_pixels.fill(-1);
        return;
    }
    std::array<GLubyte, width * warning_height * 4> pixels{};
    glReadPixels(0, 0, width, warning_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (glGetError() != GL_NO_ERROR) {
        warning_pixels.fill(-1);
        return;
    }
    warning_pixels.fill(0);
    warning_list_pixels.fill(0);
    for (int y = 0; y < warning_height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto* pixel = &pixels[(x + (warning_height - 1 - y) * width) * 4];
            if (gray_screen_background && y >= 38) {
                // The reverse-blend warning test counts changes to gray across arrows and text.
                warning_pixels[3] += pixel[0] != screen_overlay_gray || pixel[1] != screen_overlay_gray ||
                                     pixel[2] != screen_overlay_gray;
                continue;
            }
            if (y < 38) {
                const auto r = pixel[0];
                const auto g = pixel[1];
                const auto b = pixel[2];
                if (b > g + 20 && b > r + 20) {
                    ++warning_list_pixels[0];
                } else if (g > r + 20 && g > b + 20) {
                    ++warning_list_pixels[1];
                } else if (r > g + 20 && r > b + 20) {
                    const auto region = x < name_detail_boundary ? 0 : 1;
                    ++warning_list_pixels[2 + region];
                    auto& peak = warning_list_pixels[4 + region];
                    peak = std::max(peak, r - std::max(g, b));
                }
                continue;
            }
            if (pixel[0] > pixel[1] + 15 && pixel[0] > pixel[2] + 15) {
                if (y >= 230) {
                    ++warning_pixels[3];
                } else {
                    ++warning_pixels[0];
                    warning_pixels[1] += x;
                    warning_pixels[2] += y;
                }
            }
        }
    }
    if (warning_pixels[0]) {
        warning_pixels[1] /= warning_pixels[0];
        warning_pixels[2] /= warning_pixels[0];
    }
}

void inspect_bed_label_buffer() {
    if (!window_bindings_match()) {
        bed_label_pixels.fill(-1);
        return;
    }
    std::array<GLubyte, width * warning_height * 4> pixels{};
    glReadPixels(0, 0, width, warning_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (glGetError() != GL_NO_ERROR) {
        bed_label_pixels.fill(-1);
        return;
    }
    bed_label_pixels.fill(0);
    struct Bounds {
        int min_x = width, min_y = warning_height, max_x = -1, max_y = -1;

        void include(int x, int y) {
            min_x = std::min(min_x, x);
            min_y = std::min(min_y, y);
            max_x = std::max(max_x, x);
            max_y = std::max(max_y, y);
        }
    } white, green;
    const auto pixel_at = [&](int x, int y) { return &pixels[(x + y * width) * 4]; };
    // The outline's 0.66 channel value stays below the white threshold.
    const auto is_white = [](const GLubyte* pixel) {
        return pixel[0] == pixel[1] && pixel[0] == pixel[2] && pixel[0] > 185;
    };
    const auto is_green = [](const GLubyte* pixel) {
        return pixel[1] > pixel[0] + 15 && pixel[1] > pixel[2] + 15;
    };
    for (int y = 0; y < warning_height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto* pixel = pixel_at(x, y);
            const auto r = pixel[0], g = pixel[1], b = pixel[2];
            if (r > g + 15 && r > b + 15) {
                ++bed_label_pixels[0];
            } else if (is_white(pixel)) {
                ++bed_label_pixels[1];
                white.include(x, y);
            } else if (r == g && g == b && r > 0) {
                ++bed_label_pixels[2];
            } else if (is_green(pixel)) {
                ++bed_label_pixels[3];
                green.include(x, y);
            }
        }
    }
    const auto measure_glyph = [&](const Bounds& bounds, auto matches, std::size_t offset) {
        if (bounds.max_x < bounds.min_x) {
            return;
        }
        bed_label_pixels[offset] = bounds.max_x - bounds.min_x + 1;
        bed_label_pixels[offset + 1] = bounds.max_y - bounds.min_y + 1;
        const int y = (bounds.min_y + bounds.max_y) / 2;
        bool previous = false;
        for (int x = bounds.min_x; x <= bounds.max_x; ++x) {
            const bool occupied = matches(pixel_at(x, y));
            bed_label_pixels[offset + 2] += occupied && !previous;
            previous = occupied;
        }
    };
    measure_glyph(white, is_white, 4);
    measure_glyph(green, is_green, 7);
}

bool check_dropped_item_alpha() {
    if (!dropped_item_alpha_probe) {
        return true;
    }
    const auto probe = *dropped_item_alpha_probe;
    dropped_item_alpha_probe.reset();
    GLint comparison = 0;
    GLfloat reference = 0.0f;
    glGetIntegerv(GL_ALPHA_TEST_FUNC, &comparison);
    glGetFloatv(GL_ALPHA_TEST_REF, &reference);
    const auto enabled = glIsEnabled(GL_ALPHA_TEST);
    glAlphaFunc(static_cast<GLenum>(probe.comparison), probe.reference);
    (probe.enabled ? glEnable : glDisable)(GL_ALPHA_TEST);
    return enabled && ((comparison == GL_NEVER && reference == 0.25f) ||
                       (comparison == GL_GREATER && reference == 0.1f));
}

TrajectoryOffsetState read_trajectory_offset() {
    TrajectoryOffsetState state{glIsEnabled(GL_POLYGON_OFFSET_FILL), 0.0f, 0.0f, 0};
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &state.factor);
    glGetFloatv(GL_POLYGON_OFFSET_UNITS, &state.units);
    glGetIntegerv(GL_DEPTH_FUNC, &state.depth_function);
    return state;
}

bool inspect_trajectory_offset(GLint expected_depth_function = GL_LESS) {
    if (!trajectory_offset) {
        return true;
    }
    const auto after = read_trajectory_offset();
    const auto before = *trajectory_offset;
    trajectory_offset.reset();
    glPolygonOffset(before.factor, before.units);
    (before.enabled ? glEnable : glDisable)(GL_POLYGON_OFFSET_FILL);
    glDepthFunc(static_cast<GLenum>(before.depth_function));
    return after.enabled && after.factor == trajectory_offset_factor && after.units == trajectory_offset_units &&
           after.depth_function == expected_depth_function;
}

void inspect_dropped_item_buffer() {
    constexpr GLenum current_program = 0x8b8d;
    constexpr GLenum vertex_array_binding = 0x85b5;
    constexpr GLenum blend_equation_rgb = 0x8009;
    constexpr GLenum blend_equation_alpha = 0x883d;
    GLint depth_function = 0;
    GLint rgb_equation = 0;
    GLint alpha_equation = 0;
    GLint cull_face = 0;
    GLint front_face = 0;
    GLint draw_buffer = 0;
    GLint read_buffer = 0;
    GLint program = -1;
    GLint vertex_array = -1;
    GLboolean depth_write = GL_FALSE;
    std::array<GLboolean, 4> color_mask{};
    GLdouble clear_depth = 0;
    glGetIntegerv(blend_equation_rgb, &rgb_equation);
    glGetIntegerv(blend_equation_alpha, &alpha_equation);
    glGetIntegerv(GL_DEPTH_FUNC, &depth_function);
    glGetIntegerv(GL_CULL_FACE_MODE, &cull_face);
    glGetIntegerv(GL_FRONT_FACE, &front_face);
    glGetIntegerv(GL_DRAW_BUFFER, &draw_buffer);
    glGetIntegerv(GL_READ_BUFFER, &read_buffer);
    glGetIntegerv(current_program, &program);
    glGetIntegerv(vertex_array_binding, &vertex_array);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
    glGetBooleanv(GL_COLOR_WRITEMASK, color_mask.data());
    glGetDoublev(GL_DEPTH_CLEAR_VALUE, &clear_depth);
    const bool alpha_restored = check_dropped_item_alpha();
    const bool offset_restored = inspect_trajectory_offset(GL_LEQUAL);
    const bool discard_matches = (glIsEnabled(rasterizer_discard) != GL_FALSE) == expect_world_rasterizer_discard;
    if (expect_world_rasterizer_discard) {
        glDisable(rasterizer_discard);
        expect_world_rasterizer_discard = false;
    }
    const double wanted_clear = dropped_terminal_clear.value_or(1.0);
    const auto wanted_front = inspect_glyph_winding ? GL_CCW : GL_CW;
    const auto wanted_cull = trajectory_cull_face ? GL_FRONT_AND_BACK : GL_FRONT;
    if (trajectory_cull_face) {
        glCullFace(static_cast<GLenum>(*trajectory_cull_face));
        trajectory_cull_face.reset();
    }
    const bool hud_completed = hud_swap_exit == HudSwapExit::completed;
    const auto expected_write = dropped_item_depth_write ? GL_TRUE : GL_FALSE;
    if (!window_blend_matches(read_fixture_blend()) ||
        rgb_equation != static_cast<GLint>(expected_glyph_blend_equation) ||
        alpha_equation != static_cast<GLint>(expected_glyph_blend_equation) ||
        !swap_raster.depth_test || swap_raster.depth_function != GL_LEQUAL || swap_raster.depth_write != expected_write ||
        (!hud_completed && (!glIsEnabled(GL_DEPTH_TEST) || depth_write != expected_write)) || depth_function != GL_LEQUAL ||
        cull_face != wanted_cull || front_face != wanted_front || draw_buffer != GL_BACK || read_buffer != GL_BACK ||
        program != 0 || vertex_array != 0 || !alpha_restored || !offset_restored || !discard_matches ||
        clear_depth != wanted_clear ||
        color_mask != frame_color_mask ||
        glGetError() != GL_NO_ERROR) {
        dropped_item_pixels.fill(-1);
        return;
    }

    std::array<GLubyte, width * warning_height * 4> pixels{};
    std::array<GLfloat, width * warning_height> depths{};
    glReadPixels(0, 0, width, warning_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glReadPixels(0, 0, width, warning_height, GL_DEPTH_COMPONENT, GL_FLOAT, depths.data());
    if (glGetError() != GL_NO_ERROR) {
        dropped_item_pixels.fill(-1);
        return;
    }

    auto& [red_count, red_left, red_right, red_bottom, red_top, red_peak, green_count, green_bright,
           green_x, green_y, blue_count, depth_count] = dropped_item_pixels;
    const auto [clip_x, clip_y, clip_width, clip_height] = frame_scissor;
    for (int y = 0; y < warning_height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto* pixel = &pixels[(x + y * width) * 4];
            const jint red = pixel[0];
            const jint green = pixel[1];
            const jint blue = pixel[2];
            if (red > green + 10 && red > blue + 10) {
                red_left = red_count ? (std::min)(red_left, x) : x;
                red_bottom = red_count ? (std::min)(red_bottom, y) : y;
                red_right = (std::max)(red_right, x);
                red_top = (std::max)(red_top, y);
                red_peak = (std::max)(red_peak, red);
                ++red_count;
            } else if (green > red + 10 && green > blue + 10) {
                ++green_count;
                if (green > 160) {
                    ++green_bright;
                    green_x += x;
                    green_y += y;
                }
            } else if (blue > red + 10 && blue > green + 10) {
                ++blue_count;
            }
            const bool outside_clip = x < clip_x || x >= clip_x + clip_width ||
                                      y < clip_y || y >= clip_y + clip_height;
            const double expected_depth = dropped_terminal_clear && outside_clip ? 0.25 : wanted_clear;
            depth_count += std::abs(depths[x + y * width] - expected_depth) < 0.00001;
        }
    }
    if (green_bright) {
        green_x /= green_bright;
        green_y /= green_bright;
    }
}

void inspect_back_buffer() {
    if (!surface || graphics_mode == GraphicsMode::frame_timing) {
        return;
    }
    if (hud_window_probe) {
        hud_window_probe->observe();
        return;
    }
    const bool trajectory = graphics_mode == GraphicsMode::trajectory;
    if (trajectory) {
        trajectory_swap_foreground = GetForegroundWindow() == surface->window();
    }
    observe_hud_swap_exit();
    std::array<GLint, 4> viewport{};
    glGetIntegerv(GL_VIEWPORT, viewport.data());
    std::array<GLint, 4> scissor{};
    glGetIntegerv(GL_SCISSOR_BOX, scissor.data());
    const bool drops = graphics_mode == GraphicsMode::dropped_items;
    const auto hud_view = next_hud_viewport;
    next_hud_viewport.reset();
    const auto& host_view = inspect_world_subviewport ? world_subviewport : frame_viewport;
    const auto& expected_view = hud_view ? *hud_view : host_view;
    const bool expected_hud_exit = !hud_view || hud_swap_exit == HudSwapExit::completed;
    const bool scissor_enabled = glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE;
    const bool scissor_matches = scissor_enabled ? scissor == frame_scissor
        : may_draw_panel_scissor() && hud_swap_exit == HudSwapExit::completed;
    if (!expected_hud_exit || !scissor_matches || viewport != expected_view ||
        glGetError() != GL_NO_ERROR) {
        visible_pixels = -1;
        notice_pixels = -1;
        notice_icon_pixels.fill(-1);
        hud_list_coverage.fill(-1);
        module_pixels = -1;
        module_left = -1;
        scene_pixels = -1;
        header_pixels = -1;
        fps_left = -1;
        unread_pixels = -1;
        inventory_span = -1;
        inventory_pixels.fill(-1);
        panel_count_pixels = -1;
        panel_history_pixels.fill(-1);
        panel_history_red_intensity = -1;
        panel_history_scissor_pixels.fill(-1);
        panel_chrome_pixels.fill(-1);
        radar_pixels.fill(-1);
        warning_pixels.fill(-1);
        bed_label_pixels.fill(-1);
        dropped_item_pixels.fill(-1);
        trajectory_pixels.fill(-1);
        return;
    }
    if (graphics_mode != GraphicsMode::standard) {
        if (graphics_mode == GraphicsMode::inventory) {
            inspect_inventory_buffer();
        } else if (graphics_mode == GraphicsMode::panel_history) {
            inspect_panel_history_buffer();
        } else if (graphics_mode == GraphicsMode::panel_history_scissor) {
            inspect_panel_history_scissor_buffer();
        } else if (graphics_mode == GraphicsMode::panel_chrome) {
            inspect_panel_chrome_buffer();
        } else if (graphics_mode == GraphicsMode::radar) {
            inspect_radar_buffer();
        } else if (graphics_mode == GraphicsMode::fireball_warning) {
            inspect_warning_buffer();
        } else if (graphics_mode == GraphicsMode::bed_labels) {
            inspect_bed_label_buffer();
        } else if (drops) {
            inspect_dropped_item_buffer();
        } else if (trajectory) {
            GLint depth_function = 0;
            GLboolean depth_write = GL_TRUE;
            const auto world_depth_function = trajectory_offset ? GL_LESS : expected_trajectory_depth_function;
            const bool offset_restored = inspect_trajectory_offset();
            bool blend_restored = true;
            if (expected_glyph_blend_equation == glyph_blend_reverse_subtract) {
                constexpr GLenum blend_equation_rgb = 0x8009;
                constexpr GLenum blend_equation_alpha = 0x883d;
                GLint rgb_equation = 0;
                GLint alpha_equation = 0;
                glGetIntegerv(blend_equation_rgb, &rgb_equation);
                glGetIntegerv(blend_equation_alpha, &alpha_equation);
                blend_restored = rgb_equation == glyph_blend_reverse_subtract &&
                                 alpha_equation == glyph_blend_reverse_subtract;
            }
            bool cull_restored = true;
            if (trajectory_cull_face) {
                GLint face = 0;
                glGetIntegerv(GL_CULL_FACE_MODE, &face);
                cull_restored = face == GL_FRONT_AND_BACK;
                glCullFace(static_cast<GLenum>(*trajectory_cull_face));
                trajectory_cull_face.reset();
            }
            glGetIntegerv(GL_DEPTH_FUNC, &depth_function);
            glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
            const bool hud_completed = hud_swap_exit == HudSwapExit::completed;
            const auto expected_write = capture_screen_equipment || inspect_trajectory_depth ? GL_TRUE : GL_FALSE;
            const bool world_raster = swap_raster.depth_test && swap_raster.cull &&
                swap_raster.depth_function == world_depth_function && swap_raster.depth_write == expected_write;
            const bool final_raster = depth_function == expected_trajectory_depth_function &&
                (hud_completed || (glIsEnabled(GL_DEPTH_TEST) && glIsEnabled(GL_CULL_FACE) && depth_write == expected_write));
            if (!window_blend_matches(read_fixture_blend()) || !world_raster || !final_raster ||
                !blend_restored || !cull_restored || !offset_restored) {
                trajectory_pixels.fill(-1);
            } else {
                ScreenEquipmentPixels pixels{};
                glReadPixels(0, 0, width, warning_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
                if (glGetError() != GL_NO_ERROR) {
                    trajectory_pixels.fill(-1);
                } else {
                    if (capture_screen_equipment) {
                        screen_equipment_pixels = pixels;
                    }
                    for (size_t index = 0; index < pixels.size(); index += 4) {
                        const auto red = pixels[index];
                        const auto green = pixels[index + 1];
                        const auto blue = pixels[index + 2];
                        // The recovered shader multiplies icon RGB by the
                        // item/dye color. Colored tints are matched by chroma;
                        // neutral tints use grayscale ranges.
                        const float sum = static_cast<float>(red) + green + blue;
                        if (red == green && green == blue) {
                            equipment_color_pixels[2] += red >= 120 && red <= 240;
                        } else if (sum >= 30.0f) {
                            const float nr = red / sum, ng = green / sum, nb = blue / sum;
                            for (const std::size_t tint : {std::size_t{0}, std::size_t{1},
                                                           std::size_t{3}, std::size_t{4}}) {
                                const auto packed = equipment_rgb[tint];
                                const float tr = static_cast<float>((packed >> 16) & 0xffu);
                                const float tg = static_cast<float>((packed >> 8) & 0xffu);
                                const float tb = static_cast<float>(packed & 0xffu);
                                const float total = tr + tg + tb;
                                if (std::abs(nr - tr / total) < 0.03f &&
                                    std::abs(ng - tg / total) < 0.03f &&
                                    std::abs(nb - tb / total) < 0.03f) {
                                    ++equipment_color_pixels[tint];
                                    break;
                                }
                            }
                        }
                        // Chainmail's recovered 0x1b tile is gray; its light
                        // gray coverage distinguishes the textured icon.
                        equipment_chain_pixels += red == green && green == blue && red >= 180 && red <= 240;
                        // The potion's blue remains distinct across the equipment glint sweep.
                        equipment_color_pixels.back() += blue > 200 && red < 100 && green < 50;
                        if (red >= 10 && red == green && green == blue) {
                            ++player_tag_pixels[0];
                            equipment_white_pixels += red > 240;
                        }
                        if (green > red + 15 && green > blue + 15) {
                            ++player_tag_pixels[1];
                        }
                        if (green > red + 15 && blue > red + 15) {
                            ++associated_cyan_pixels;
                        }
                        if (red > green + 15) {
                            ++trajectory_pixels[blue > green + 15 ? 1 : 0];
                            if (inspect_world_subviewport && blue > green + 15) {
                                const auto [x, y, w, h] = world_subviewport;
                                const auto px = static_cast<GLint>((index / 4) % width);
                                const auto py = static_cast<GLint>((index / 4) / width);
                                trajectory_outside_viewport += px < x || px >= x + w || py < y || py >= y + h;
                            }
                            associated_bottom = (std::min)(associated_bottom, static_cast<jint>(index / (4 * width)));
                        }
                        if (red > green + 15) {
                            ++trajectory_pixels[blue > green + 15 ? 1 : 0];
                            if (inspect_world_subviewport && blue > green + 15) {
                                const auto [x, y, w, h] = world_subviewport;
                                const auto px = static_cast<GLint>((index / 4) % width);
                                const auto py = static_cast<GLint>((index / 4) / width);
                                trajectory_outside_viewport += px < x || px >= x + w || py < y || py >= y + h;
                            }
                        }
                    }
                }
            }
            if (inspect_trajectory_depth) {
                std::array<GLfloat, width * warning_height> depths{};
                glReadPixels(0, 0, width, warning_height, GL_DEPTH_COMPONENT, GL_FLOAT, depths.data());
                if (glGetError() == GL_NO_ERROR) {
                    trajectory_depth_pixels = static_cast<jint>(std::count_if(depths.begin(), depths.end(),
                        [](GLfloat depth) { return depth < 1.0f; }));
                }
            }
        } else if (graphics_mode != GraphicsMode::panel_badge) {
            inspect_panel_count_buffer();
        }
        visible_pixels = 0;
        notice_pixels = 0;
        return;
    }
    std::array<GLubyte, width * height * 4> pixels{};
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (glGetError() != GL_NO_ERROR) {
        hud_list_coverage.fill(-1);
        return;
    }
    // Alpha preserves the glyph coverage as the RGB color wave changes.
    auto coverage = hud_list_coverage.begin();
    for (int y = height - hud_list_probe_height; y < height; ++y) {
        for (int x = width - hud_list_probe_width; x < width; ++x) {
            *coverage++ = pixels[(x + y * width) * 4 + 3];
        }
    }
    hud_rightmost = -1;
    visible_pixels = 0;
    hud_background_run = 0;
    notice_pixels = 0;
    notice_icon_pixels = empty_notice_icon_pixels;
    module_pixels = 0;
    module_left = width;
    scene_pixels = 0;
    header_pixels = 0;
    fps_left = width;
    unread_pixels = 0;
    bool outside_regions = false;
    auto& [green_right, green_bottom] = hud_green_bounds;
    auto& [green_icon, yellow_icon, red_icon, icon_left, icon_right, gray_message] = notice_icon_pixels;
    for (int y = 0; y < height; ++y) {
        jint green_run = 0;
        jint background_run = 0;
        hud_green_runs[y] = 0;
        for (int x = 0; x < width; ++x) {
            const auto* pixel = &pixels[(x + y * width) * 4];
            const bool backdrop = x < width / 2 && y >= height - 32 &&
                pixel[0] > 0 && pixel[0] <= panel_background_gray &&
                pixel[0] == pixel[1] && pixel[0] == pixel[2];
            background_run = backdrop ? background_run + 1 : 0;
            hud_background_run = std::max(hud_background_run, background_run);
            const bool green = pixel[1] > pixel[0] + 24 && pixel[1] > pixel[2] + 24;
            green_run = green ? green_run + 1 : 0;
            hud_green_runs[y] = (std::max)(hud_green_runs[y], green_run);
            if (!(pixel[0] || pixel[1] || pixel[2])) {
                continue;
            }
            hud_rightmost = (std::max)(hud_rightmost, static_cast<jint>(x));
            if (inspect_open_panel) {
                if (y < height / 2 && x < width / 2 && pixel[1] > pixel[0] + 24 && pixel[2] > pixel[0] + 24) {
                    unread_pixels |= 2;
                }
                continue;
            }
            if (inspect_unread && y < height / 2 && x < width / 2) {
                unread_pixels |= 1;
                if (pixel[1] > pixel[0] + 24 && pixel[2] > pixel[0] + 24) {
                    unread_pixels |= 2;
                } else if (pixel[0] == pixel[1] && pixel[0] == pixel[2]) {
                    if (pixel[0] > 64) {
                        unread_pixels |= 4;
                    } else if (x >= 6 && x < 10 && y >= 7 && y <= 12) {
                        // At rest this region is inside the backdrop and left of the icon.
                        unread_pixels |= 8;
                    }
                }
                continue;
            }
            if (x >= 4 && y >= 20 && y <= 30) {
                // The newest status row's icon and message sit above the progress bar.
                // Original Drip statuses can be wider than half of this narrow fixture.
                const bool yellow = pixel[0] > pixel[2] + 24 && pixel[1] > pixel[2] + 24 && pixel[0] >= pixel[1];
                const bool red = pixel[0] > pixel[1] + 24 && pixel[0] > pixel[2] + 24;
                green_icon += green;
                yellow_icon += yellow;
                red_icon += red;
                if (green || yellow || red) {
                    icon_left = (std::min)(icon_left, static_cast<jint>(x));
                    icon_right = (std::max)(icon_right, static_cast<jint>(x));
                }
                gray_message += x >= 122 && x < 155 && pixel[0] > 36 &&
                                pixel[0] == pixel[1] && pixel[0] == pixel[2];
            }
            if (green) {
                green_right = (std::max)(green_right, static_cast<jint>(x));
                if (green_bottom == -1) {
                    green_bottom = y;
                }
            }
            if (y >= height / 2 && y < height - 4) {
                header_pixels += green ? 1 : 0;
                // Version text peaks at 0xaa. The brighter gray identifies the FPS row.
                if (pixel[0] > 0xaa && pixel[0] == pixel[1] && pixel[0] == pixel[2]) {
                    fps_left = std::min(fps_left, static_cast<jint>(x));
                }
            }
            // At scale 0.75 the rounded top row reaches 34 pixels below the top edge.
            if (y >= height - 34 && y < height - 4 && x >= 4 && x < width / 2) {
                ++visible_pixels;
                scene_pixels += pixel[0] > pixel[1] + 32 && pixel[2] > pixel[1] + 32 ? 1 : 0;
            } else if (y > height - 17 && x >= width / 2) {
                if (pixel[0] > pixel[1] + 24) {
                    ++module_pixels;
                    module_left = (std::min)(module_left, static_cast<jint>(x));
                }
            } else if (y >= 8 && y <= height - 17 && x >= 4) {
                if (green && y >= 12 && y <= 17) {
                    notice_pixels |= 4;
                } else if (pixel[2] > pixel[0] + 24 && pixel[2] > pixel[1] + 24 && y >= 12 && y <= 17) {
                    notice_pixels |= 8;
                } else if (pixel[0] == pixel[1] && pixel[0] == pixel[2]) {
                    notice_pixels |= pixel[0] > 36 ? 2 : 1;
                }
            } else if (y >= height - 4 && x >= 4) {
                // Two original-width notice rows can clip at the top of the 64-pixel fixture.
            } else {
                outside_regions = true;
            }
        }
    }
    if (outside_regions) {
        visible_pixels = notice_pixels = -1;
        notice_icon_pixels.fill(-1);
    }
}

}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_loadClient(JNIEnv* env, jclass, jstring path) {
    if (client.start) {
        return OPENDRIP_ALREADY_STARTED;
    }
    const auto length = env->GetStringLength(path);
    std::wstring native_path(static_cast<size_t>(length), L'\0');
    const jchar* characters = env->GetStringChars(path, nullptr);
    if (!characters) {
        return OPENDRIP_HOST_FAILURE;
    }
    std::copy_n(characters, length, native_path.begin());
    env->ReleaseStringChars(path, characters);
    // Model a loader thread with no pre-existing JNI environment.
    HMODULE dll = nullptr;
    std::thread loader([&] { dll = LoadLibraryW(native_path.c_str()); });
    loader.join();
    if (!dll) {
        return OPENDRIP_HOST_FAILURE;
    }
    const ClientApi api{
        client_function<decltype(client.start)>(dll, "opendrip_jvm_start"),
        client_function<decltype(client.brightness)>(dll, "opendrip_jvm_set_brightness"),
        client_function<decltype(client.hud)>(dll, "opendrip_jvm_set_hud"),
        client_function<decltype(client.hud_settings)>(dll, "opendrip_jvm_set_hud_settings"),
        client_function<decltype(client.hud_header)>(dll, "opendrip_jvm_set_hud_header"),
        client_function<decltype(client.hud_unread)>(dll, "opendrip_jvm_set_hud_unread"),
        client_function<decltype(client.hud_panel_settings)>(dll, "opendrip_jvm_set_hud_panel_settings"),
        client_function<decltype(client.hud_panel_count)>(dll, "opendrip_jvm_set_hud_panel_count"),
        client_function<decltype(client.hud_panel_border)>(dll, "opendrip_jvm_set_hud_panel_border_state"),
        client_function<decltype(client.hud_panel_inbox)>(dll, "opendrip_jvm_set_hud_panel_inbox"),
        client_function<decltype(client.enqueue_hud_panel_slot)>(dll, "opendrip_jvm_enqueue_hud_panel_slot"),
        client_function<decltype(client.hud_panel_outbound)>(dll, "opendrip_jvm_set_hud_panel_outbound"),
        client_function<decltype(client.hud_panel_input_bytes)>(dll, "opendrip_jvm_set_hud_panel_input_bytes"),
        client_function<decltype(client.take_hud_panel_outbound_slot)>(dll, "opendrip_jvm_take_hud_panel_outbound_slot"),
        client_function<decltype(client.post_hud_panel_record)>(dll, "opendrip_jvm_post_hud_panel_record"),
        client_function<decltype(client.clear_hud_panel_records)>(dll, "opendrip_jvm_clear_hud_panel_records"),
        client_function<decltype(client.dismiss_hud_panel)>(dll, "opendrip_jvm_dismiss_hud_panel"),
        client_function<decltype(client.scroll_hud_panel)>(dll, "opendrip_jvm_scroll_hud_panel"),
        client_function<decltype(client.set_hud_panel_text_scale)>(dll, "opendrip_jvm_set_hud_panel_text_scale"),
        client_function<decltype(client.hud_panel_hotkey)>(dll, "opendrip_jvm_set_hud_panel_hotkey"),
        client_function<decltype(client.edit_hud_panel)>(dll, "opendrip_jvm_edit_hud_panel"),
        client_function<decltype(client.insert_hud_panel)>(dll, "opendrip_jvm_insert_hud_panel_text"),
        client_function<decltype(client.copy_hud_panel)>(dll, "opendrip_jvm_copy_hud_panel_selection"),
        client_function<decltype(client.take_hud_panel)>(dll, "opendrip_jvm_take_hud_panel_submission"),
        client_function<decltype(client.hud_inventory_hint)>(dll, "opendrip_jvm_set_hud_inventory_hint"),
        client_function<decltype(client.hud_inventory_watch)>(dll, "opendrip_jvm_watch_hud_inventory"),
        client_function<decltype(client.hud_radar)>(dll, "opendrip_jvm_set_hud_radar"),
        client_function<decltype(client.hud_radar_policy)>(dll, "opendrip_jvm_set_hud_radar_policy"),
        client_function<decltype(client.hud_radar_roster)>(dll, "opendrip_jvm_set_hud_radar_roster"),
        client_function<decltype(client.hud_radar_roster_name)>(dll, "opendrip_jvm_set_hud_radar_roster_name"),
        client_function<decltype(client.hud_player_exclusions)>(dll, "opendrip_jvm_set_hud_player_exclusions"),
        client_function<decltype(client.fireball_warning)>(dll, "opendrip_jvm_set_hud_fireball_warning"),
        client_function<decltype(client.bed_labels)>(dll, "opendrip_jvm_set_hud_bed_labels"),
        client_function<decltype(client.dropped_items)>(dll, "opendrip_jvm_set_dropped_items"),
        client_function<decltype(client.block_highlights)>(dll, "opendrip_jvm_set_block_highlights"),
        client_function<decltype(client.trajectory)>(dll, "opendrip_jvm_set_trajectory"),
        client_function<decltype(client.trajectory_palette)>(dll, "opendrip_jvm_set_trajectory_palette"),
        client_function<decltype(client.associated_marker)>(dll, "opendrip_jvm_set_associated_marker"),
        client_function<decltype(client.tracked_association)>(dll, "opendrip_jvm_set_tracked_association"),
        client_function<decltype(client.tracked_association_turn)>(dll, "opendrip_jvm_set_tracked_association_turn"),
        client_function<decltype(client.view_override)>(dll, "opendrip_jvm_set_view_override"),
        client_function<decltype(client.view_distance)>(dll, "opendrip_jvm_set_view_distance"),
        client_function<decltype(client.secondary_association)>(dll, "opendrip_jvm_set_secondary_association"),
        client_function<decltype(client.secondary_window_actions)>(dll, "opendrip_jvm_set_secondary_window_actions"),
        client_function<decltype(client.blocking_axe)>(dll, "opendrip_jvm_set_blocking_axe"),
        client_function<decltype(client.blocking_axe_buckets)>(dll, "opendrip_jvm_set_blocking_axe_buckets"),
        client_function<decltype(client.blocking_axe_selection)>(dll, "opendrip_jvm_set_blocking_axe_selection"),
        client_function<decltype(client.blocking_axe_hold)>(dll, "opendrip_jvm_set_blocking_axe_hold"),
        client_function<decltype(client.mushroom_stew)>(dll, "opendrip_jvm_set_mushroom_stew"),
        client_function<decltype(client.set_module26)>(dll, "opendrip_jvm_set_module26"),
        client_function<decltype(client.offhand_totem)>(dll, "opendrip_jvm_set_offhand_totem"),
        client_function<decltype(client.module39)>(dll, "opendrip_jvm_set_module39"),
        client_function<decltype(client.player_skeleton)>(dll, "opendrip_jvm_set_player_skeleton"),
        client_function<decltype(client.player_skeleton_v2)>(dll, "opendrip_jvm_set_player_skeleton_v2"),
        client_function<decltype(client.player_boxes)>(dll, "opendrip_jvm_set_player_boxes"),
        client_function<decltype(client.player_model)>(dll, "opendrip_jvm_set_player_model"),
        client_function<decltype(client.player_tags)>(dll, "opendrip_jvm_set_player_tags"),
        client_function<decltype(client.player_tag_equipment)>(dll, "opendrip_jvm_set_player_tag_equipment"),
        client_function<decltype(client.player_tag_equipment_v2)>(dll, "opendrip_jvm_set_player_tag_equipment_v2"),
        client_function<decltype(client.player_screen_equipment)>(dll, "opendrip_jvm_set_player_screen_equipment"),
        client_function<decltype(client.player_screen_overlay)>(dll, "opendrip_jvm_set_player_screen_overlay"),
        client_function<decltype(client.player_screen_overlay_v2)>(dll, "opendrip_jvm_set_player_screen_overlay_v2"),
        client_function<decltype(client.position_trail)>(dll, "opendrip_jvm_set_position_trail"),
        client_function<decltype(client.position_trail_policy)>(dll, "opendrip_jvm_set_position_trail_policy"),
        client_function<decltype(client.test_position_trail_active)>(dll,
            "opendrip_jvm_set_test_position_trail_active"),
        client_function<decltype(client.test_block_in_reason_one)>(dll,
            "opendrip_jvm_set_test_block_in_reason_one"),
        client_function<decltype(client.set_backtrack)>(dll, "opendrip_jvm_set_backtrack"),
        client_function<decltype(client.set_lag_range)>(dll, "opendrip_jvm_set_lag_range"),
        client_function<decltype(client.query_native_read)>(dll, "opendrip_jvm_query_native_read"),
        client_function<decltype(client.query_native_write)>(dll, "opendrip_jvm_query_native_write"),
        client_function<decltype(client.set_test_write_delay)>(dll, "opendrip_jvm_set_test_write_delay"),
        client_function<decltype(client.set_reach_range)>(dll, "opendrip_jvm_set_reach_range"),
        client_function<decltype(client.get_reach_range)>(dll, "opendrip_jvm_get_reach_range"),
        client_function<decltype(client.set_reach_history)>(dll, "opendrip_jvm_set_reach_history"),
        client_function<decltype(client.set_reach_hit)>(dll, "opendrip_jvm_set_reach_hit"),
        client_function<decltype(client.set_fast_break)>(dll, "opendrip_jvm_set_fast_break"),
        client_function<decltype(client.set_fast_place)>(dll, "opendrip_jvm_set_fast_place"),
        client_function<decltype(client.set_module28)>(dll, "opendrip_jvm_set_module28"),
        client_function<decltype(client.set_module3)>(dll, "opendrip_jvm_set_module3"),
        client_function<decltype(client.set_module13)>(dll, "opendrip_jvm_set_module13"),
        client_function<decltype(client.set_module14)>(dll, "opendrip_jvm_set_module14"),
        client_function<decltype(client.set_module1)>(dll, "opendrip_jvm_set_module1"),
        client_function<decltype(client.set_module7)>(dll, "opendrip_jvm_set_module7"),
        client_function<decltype(client.set_module33_refill)>(dll, "opendrip_jvm_set_module33_refill"),
        client_function<decltype(client.set_module34)>(dll, "opendrip_jvm_set_module34"),
        client_function<decltype(client.set_module15_transfer)>(dll, "opendrip_jvm_set_module15_transfer"),
        client_function<decltype(client.set_module35)>(dll, "opendrip_jvm_set_module35"),
        client_function<decltype(client.set_module36)>(dll, "opendrip_jvm_set_module36"),
        client_function<decltype(client.set_module37)>(dll, "opendrip_jvm_set_module37"),
        client_function<decltype(client.set_module38)>(dll, "opendrip_jvm_set_module38"),
        client_function<decltype(client.set_secondary_activity_time)>(dll, "opendrip_jvm_set_module38_attack_time"),
        client_function<decltype(client.set_module44)>(dll, "opendrip_jvm_set_module44"),
        client_function<decltype(client.hud_list)>(dll, "opendrip_jvm_set_hud_list"),
        client_function<decltype(client.hud_list_catalog)>(dll, "opendrip_jvm_set_hud_list_catalog"),
        client_function<decltype(client.hud_list_live)>(dll, "opendrip_jvm_set_hud_list_live"),
        client_function<decltype(client.hud_module_key)>(dll, "opendrip_jvm_set_hud_module_key"),
        client_function<decltype(client.set_misplace)>(dll, "opendrip_jvm_set_misplace"),
        client_function<decltype(client.notice)>(dll, "opendrip_jvm_post_notice"),
        client_function<decltype(client.hud_status)>(dll, "opendrip_jvm_set_hud_status"),
        client_function<decltype(client.self_status)>(dll, "opendrip_jvm_get_self_status"),
        client_function<decltype(client.debug_command)>(dll, "opendrip_jvm_debug_command"),
        client_function<decltype(client.module_change)>(dll, "opendrip_jvm_post_module_change"),
        client_function<decltype(client.stop)>(dll, "opendrip_jvm_stop"),
    };
    if (!api.start || !api.brightness || !api.hud || !api.hud_settings || !api.hud_header || !api.hud_unread ||
        !api.hud_panel_settings || !api.hud_panel_count || !api.hud_panel_border || !api.hud_panel_inbox ||
        !api.hud_panel_outbound || !api.hud_panel_input_bytes || !api.take_hud_panel_outbound_slot ||
        !api.enqueue_hud_panel_slot || !api.post_hud_panel_record || !api.clear_hud_panel_records ||
        !api.dismiss_hud_panel ||
        !api.scroll_hud_panel || !api.set_hud_panel_text_scale || !api.hud_panel_hotkey ||
        !api.edit_hud_panel || !api.insert_hud_panel || !api.copy_hud_panel || !api.take_hud_panel ||
        !api.hud_inventory_hint || !api.hud_inventory_watch || !api.hud_radar || !api.hud_radar_policy ||
        !api.hud_radar_roster || !api.hud_radar_roster_name || !api.hud_player_exclusions ||
        !api.fireball_warning || !api.bed_labels || !api.dropped_items || !api.block_highlights ||
        !api.trajectory || !api.trajectory_palette || !api.associated_marker ||
        !api.tracked_association || !api.tracked_association_turn || !api.view_override || !api.view_distance ||
        !api.secondary_association ||
        !api.secondary_window_actions ||
        !api.blocking_axe || !api.blocking_axe_buckets || !api.blocking_axe_selection || !api.blocking_axe_hold ||
        !api.mushroom_stew || !api.set_module26 || !api.offhand_totem || !api.module39 ||
        !api.player_skeleton || !api.player_skeleton_v2 || !api.player_boxes || !api.player_model || !api.player_tags ||
        !api.player_tag_equipment || !api.player_tag_equipment_v2 || !api.player_screen_equipment ||
        !api.player_screen_overlay || !api.player_screen_overlay_v2 ||
        !api.position_trail || !api.position_trail_policy || !api.test_position_trail_active ||
        !api.test_block_in_reason_one ||
        !api.set_backtrack || !api.set_lag_range || !api.query_native_read || !api.query_native_write ||
        !api.set_test_write_delay ||
        !api.set_reach_range || !api.get_reach_range || !api.set_reach_history ||
        !api.set_reach_hit || !api.set_fast_break || !api.set_fast_place || !api.set_module28 || !api.set_module3 ||
        !api.set_module13 ||
        !api.set_module14 ||
        !api.set_module1 ||
        !api.set_module35 || !api.set_module36 || !api.set_module37 ||
        !api.set_module38 || !api.set_secondary_activity_time || !api.set_module44 || !api.set_module7 || !api.set_module33_refill ||
        !api.set_module15_transfer || !api.set_module34 ||
        !api.hud_list ||
        !api.hud_list_catalog || !api.hud_list_live || !api.hud_module_key || !api.set_misplace || !api.notice ||
        !api.hud_status || !api.self_status || !api.debug_command || !api.module_change || !api.stop ||
        GetProcAddress(dll, "Agent_OnAttach")) {
        FreeLibrary(dll);
        return OPENDRIP_HOST_FAILURE;
    }
    client = api;
    client_library = dll;
    return OPENDRIP_OK;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_bootstrapStatus(JNIEnv* env, jclass) {
    const auto get = client_library ? client_function<decltype(&opendrip_bootstrap_get_status)>(
        client_library, "opendrip_bootstrap_get_status") : nullptr;
    OpenDripBootstrapStatusV1 status{};
    status.size = sizeof(status);
    if (!get || get(&status) != OPENDRIP_OK) return nullptr;
    const jint values[]{status.phase, status.result, status.version, static_cast<jint>(status.win32_error)};
    const auto result = env->NewIntArray(4);
    if (result) env->SetIntArrayRegion(result, 0, 4, values);
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_nioBinding(JNIEnv* env, jclass) {
    const auto get = client_library ? client_function<decltype(&opendrip_jvm_get_nio_binding)>(
        client_library, "opendrip_jvm_get_nio_binding") : nullptr;
    OpenDripJvmNioBindingV1 status{};
    status.size = sizeof(status);
    if (!get || get(&status) != OPENDRIP_OK) return nullptr;
    const jint values[]{static_cast<jint>(status.bindings), static_cast<jint>(status.callbacks),
                        static_cast<jint>(status.ambiguous), static_cast<jint>(status.dead),
                        static_cast<jint>(status.slot_bindings[0]), static_cast<jint>(status.slot_bindings[1]),
                        static_cast<jint>(status.slot_bindings[2]), static_cast<jint>(status.slot_bindings[3]),
                        static_cast<jint>(status.slot_callbacks[0]), static_cast<jint>(status.slot_callbacks[1]),
                        static_cast<jint>(status.slot_callbacks[2]), static_cast<jint>(status.slot_callbacks[3]),
                        static_cast<jint>(status.slot_wrapper_calls[0]), static_cast<jint>(status.slot_wrapper_calls[1]),
                        static_cast<jint>(status.slot_wrapper_calls[2]), static_cast<jint>(status.slot_wrapper_calls[3])};
    const auto result = env->NewIntArray(16);
    if (result) env->SetIntArrayRegion(result, 0, 16, values);
    return result;
}

extern "C" JNIEXPORT jstring JNICALL Java_Fixture_nioError(JNIEnv* env, jclass) {
    const auto get = client_library ? client_function<decltype(&opendrip_jvm_get_nio_binding)>(
        client_library, "opendrip_jvm_get_nio_binding") : nullptr;
    OpenDripJvmNioBindingV1 status{};
    status.size = sizeof(status);
    if (!get || get(&status) != OPENDRIP_OK) return env->NewStringUTF("");
    status.error[sizeof(status.error) - 1] = '\0';
    return env->NewStringUTF(status.error[0] ? status.error : "ok");
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setNioThreadDescription(JNIEnv* env, jclass, jstring name) {
    using SetThreadDescriptionFn = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    const auto set = reinterpret_cast<SetThreadDescriptionFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription")));
    if (!set) return 0;
    std::wstring text;
    if (name) {
        const jsize length = env->GetStringLength(name);
        const jchar* chars = env->GetStringChars(name, nullptr);
        if (!chars) return 0;
        text.assign(chars, chars + length);
        env->ReleaseStringChars(name, chars);
    }
    const HRESULT status = set(GetCurrentThread(), text.c_str());
    return SUCCEEDED(status) ? 1 : 0;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_retryBootstrap(JNIEnv*, jclass) {
    const auto retry = client_library ? client_function<decltype(&opendrip_bootstrap_start)>(
        client_library, "opendrip_bootstrap_start") : nullptr;
    return retry ? retry() : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_releaseClientHandle(JNIEnv*, jclass) {
    return client_library && FreeLibrary(client_library) ? OPENDRIP_OK : OPENDRIP_HOST_FAILURE;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_startClient(JNIEnv* env, jclass, jint version,
                                                         jboolean enabled) {
    if (!client.start) {
        return OPENDRIP_NOT_STARTED;
    }
    JavaVM* vm = nullptr;
    return env->GetJavaVM(&vm) == JNI_OK ? client.start(vm, version, enabled) : OPENDRIP_HOST_FAILURE;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_startClientDetached(JNIEnv* env, jclass, jint version) {
    if (!client.start) {
        return OPENDRIP_NOT_STARTED;
    }
    JavaVM* vm = nullptr;
    if (env->GetJavaVM(&vm) != JNI_OK) {
        return OPENDRIP_HOST_FAILURE;
    }
    jint status = OPENDRIP_HOST_FAILURE;
    std::thread worker([&] { status = client.start(vm, version, false); });
    worker.join();
    return status;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setClientBrightness(JNIEnv*, jclass, jboolean enabled) {
    return client.brightness ? client.brightness(enabled) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setClientHud(JNIEnv*, jclass, jboolean enabled) {
    return client.hud ? client.hud(enabled) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_postNotice(JNIEnv*, jclass, jboolean valid) {
    const OpenDripHudNoticeEventV1 event{sizeof(event), "Ready", "Client ready", 0, '!', 0};
    return client.notice ? client.notice(valid ? &event : nullptr) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_postModuleChange(JNIEnv*, jclass, jboolean valid) {
    return client.module_change ? client.module_change(valid ? "Module test" : nullptr, 1) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_postModuleChangeDir(JNIEnv*, jclass, jboolean enabled) {
    return client.module_change ? client.module_change("Module test", enabled ? 1 : 0) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_selfStatus(JNIEnv* env, jclass) {
    OpenDripJvmSelfStatusV1 state{};
    state.size = sizeof(state);
    if (!client.self_status || client.self_status(&state) != OPENDRIP_OK) return nullptr;
    const jint values[]{static_cast<jint>(state.state), static_cast<jint>(state.count)};
    const auto result = env->NewIntArray(2);
    if (result) env->SetIntArrayRegion(result, 0, 2, values);
    return result;
}

extern "C" JNIEXPORT jstring JNICALL Java_Fixture_selfStatusMessage(JNIEnv* env, jclass) {
    OpenDripJvmSelfStatusV1 state{};
    state.size = sizeof(state);
    if (!client.self_status || client.self_status(&state) != OPENDRIP_OK) return env->NewStringUTF("");
    state.message[sizeof(state.message) - 1] = '\0';
    return env->NewStringUTF(state.message);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_debugCommand(JNIEnv* env, jclass, jstring command) {
    if (!client.debug_command) return OPENDRIP_NOT_STARTED;
    if (!command) return OPENDRIP_INVALID_ARGUMENT;
    const char* text = env->GetStringUTFChars(command, nullptr);
    if (!text) return OPENDRIP_HOST_FAILURE;
    const int result = client.debug_command(text);
    env->ReleaseStringUTFChars(command, text);
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudStatus(JNIEnv*, jclass, jint state) {
    const OpenDripHudStatusV1 status{state == -1 ? 0U : static_cast<uint32_t>(sizeof(status)),
                                     static_cast<uint32_t>(state), "Status ready", "Red state",
                                     "Yellow state", "Accent state"};
    return client.hud_status ? client.hud_status(state == -2 ? nullptr : &status) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudTheme(JNIEnv*, jclass, jint preset) {
    OpenDripJvmHudSettingsV1 settings{sizeof(settings), 0.5f, 0, 1, 0, 0, 1, 1, 0, 0, 0};
    switch (preset) {
        case 1:
            break;
        case 2:
        case 14:
        case 15:
            settings.mode = 1;
            settings.accent_green = 0;
            settings.accent_blue = 1;
            settings.show_fps = 0;
            settings.lowercase_notices = 1;
            if (preset == 14) {
                settings.scale = 0.375f;
            }
            if (preset == 15) {
                settings.show_notices = 0;
            }
            break;
        case 3:
        case 4:
            settings.mode = 1;
            settings.scale = preset == 3 ? 0.75f : 0.5f;
            settings.rounded = 1;
            settings.show_notices = 0;
            break;
        case 5:
        case 9:
        case 10:
        case 17:
            settings.show_fps = 0;
            settings.show_notices = 0;
            settings.rounded = preset == 9 || preset == 17;
            settings.effects = preset == 17;
            if (preset == 10) {
                settings.scale = 0.375f;
            }
            break;
        case 6:
        case 7:
            settings.mode = preset == 7;
            settings.rounded = 1;
            settings.show_notices = 0;
            break;
        case 8:
            settings.mode = 1;
            settings.show_notices = 0;
            break;
        case 11:
            settings.scale = 0.375f;
            settings.show_fps = 0;
            break;
        case 12:
            settings.scale = 1.25f;
            settings.show_fps = 0;
            settings.show_notices = 0;
            break;
        case 13:
            settings.show_notices = 0;
            break;
        case 16:
            settings.show_notices = 255;
            settings.rounded = 2;
            settings.effects = 3;
            settings.lowercase_notices = 4;
            break;
        case 18:
        case 19:
            // Default-on watermark settings, with the FPS counter toggled separately.
            settings.accent_red = settings.accent_green = settings.accent_blue = 0.8f;
            settings.rounded = 1;
            settings.show_fps = preset == 19;
            break;
        default:
            settings.scale = 0;
            break;
    }
    return client.hud_settings ? client.hud_settings(&settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudHeader(JNIEnv*, jclass, jint flags) {
    const OpenDripJvmHudHeaderV1 header{sizeof(header), (flags & 1) != 0, (flags & 2) != 0,
                                      (flags & 4) != 0, (flags & 8) != 0};
    return client.hud_header ? client.hud_header(flags >= 0 ? &header : nullptr) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudUnread(JNIEnv*, jclass, jint count,
                                                            jboolean available, jboolean open, jfloat panel_scale,
                                                            jint icon_rgb, jfloat left_offset) {
    const auto channel = [icon_rgb](unsigned shift) { return ((icon_rgb >> shift) & 0xff) / 255.0f; };
    const OpenDripJvmHudUnreadV1 unread{sizeof(unread), static_cast<uint32_t>(count), panel_scale, left_offset,
                                        channel(16), channel(8), channel(0), available, open};
    const auto result = client.hud_unread ? client.hud_unread(count >= 0 ? &unread : nullptr) : OPENDRIP_NOT_STARTED;
    if (result == OPENDRIP_OK) {
        fixture_panel_requested = count >= 0 && open;
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudPanelSettings(JNIEnv*, jclass, jint flags) {
    const OpenDripJvmHudPanelSettingsV1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), (flags & 1) != 0, (flags & 2) != 0,
    };
    return client.hud_panel_settings ? client.hud_panel_settings(flags == -1 ? nullptr : &settings)
                                     : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudPanelCount(
    JNIEnv*, jclass, jint preset, jint count, jint anchor, jboolean available) {
    const OpenDripJvmHudPanelCountV1 status{
        static_cast<uint32_t>(sizeof(status)) - (preset == -2 ? 1U : 0U),
        static_cast<int32_t>(count), static_cast<int32_t>(anchor), available,
    };
    return client.hud_panel_count ? client.hud_panel_count(preset == -1 ? nullptr : &status) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudPanelBorder(JNIEnv*, jclass, jint state) {
    return client.hud_panel_border(static_cast<uint8_t>(state));
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudPanelInbox(
    JNIEnv*, jclass, jint ready, jboolean list_available) {
    const OpenDripJvmHudPanelInboxV1 inbox{
        ready == -2 ? 0U : static_cast<uint32_t>(sizeof(inbox)), ready == 1, list_available,
    };
    return client.hud_panel_inbox(ready == -1 ? nullptr : &inbox);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_enqueueHudPanelSlot(JNIEnv* env, jclass, jbyteArray slot) {
    if (!slot) {
        return client.enqueue_hud_panel_slot(nullptr, 0);
    }
    const auto size = static_cast<size_t>(env->GetArrayLength(slot));
    auto* bytes = env->GetByteArrayElements(slot, nullptr);
    if (!bytes) {
        return OPENDRIP_HOST_FAILURE;
    }
    const int status = client.enqueue_hud_panel_slot(reinterpret_cast<const uint8_t*>(bytes), size);
    env->ReleaseByteArrayElements(slot, bytes, JNI_ABORT);
    return status;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudPanelOutbound(JNIEnv*, jclass, jint enabled) {
    return client.hud_panel_outbound(static_cast<uint8_t>(enabled));
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudPanelInputBytes(JNIEnv*, jclass, jint enabled) {
    return client.hud_panel_input_bytes(static_cast<uint8_t>(enabled));
}

extern "C" JNIEXPORT jstring JNICALL Java_Fixture_readHudPanelOutboundSlot(
    JNIEnv* env, jclass, jint capacity, jboolean destination, jboolean required) {
    constexpr uint8_t sentinel = 0xa5;
    std::array<uint8_t, OPENDRIP_JVM_HUD_PANEL_SLOT_SIZE + 1> buffer;
    buffer.fill(sentinel);
    const auto limit = static_cast<size_t>(std::clamp(capacity, 0, static_cast<jint>(buffer.size())));
    size_t size = 0;
    const int status = client.take_hud_panel_outbound_slot(destination ? buffer.data() : nullptr, limit,
                                                           required ? &size : nullptr);
    const size_t copied = status == OPENDRIP_OK && destination && required ? size : 0;
    if (copied > limit || !std::all_of(buffer.data() + copied, buffer.data() + buffer.size(),
                                      [=](uint8_t byte) { return byte == sentinel; })) {
        return env->NewStringUTF("unexpected write outside copied bytes");
    }
    std::string result = std::to_string(status) + " " + std::to_string(size);
    if (copied) {
        result += " ";
        constexpr char digits[] = "0123456789abcdef";
        for (size_t i = 0; i < copied; ++i) {
            result += digits[buffer[i] >> 4];
            result += digits[buffer[i] & 15];
        }
    }
    return env->NewStringUTF(result.c_str());
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_editHudPanel(
    JNIEnv*, jclass, jint key, jboolean shift, jboolean control) {
    return client.edit_hud_panel(static_cast<uint32_t>(key), shift, control);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_insertHudPanel(
    JNIEnv* env, jclass, jstring text, jboolean paste) {
    const char* bytes = env->GetStringUTFChars(text, nullptr);
    if (!bytes) {
        return OPENDRIP_HOST_FAILURE;
    }
    const int status = client.insert_hud_panel(bytes, paste);
    env->ReleaseStringUTFChars(text, bytes);
    return status;
}

extern "C" JNIEXPORT jstring JNICALL Java_Fixture_readHudPanelText(
    JNIEnv* env, jclass, jboolean submission, jint capacity, jboolean cut, jboolean hexadecimal) {
    std::array<char, 128> buffer{};
    size_t required = 0;
    const auto limit = static_cast<size_t>(std::clamp(capacity, 0, static_cast<jint>(buffer.size())));
    char* destination = capacity < 0 ? nullptr : buffer.data();
    const int status = submission ? client.take_hud_panel(destination, limit, &required)
                                  : client.copy_hud_panel(destination, limit, &required, cut);
    std::string result = std::to_string(status) + " " + std::to_string(required);
    if (status == OPENDRIP_OK && destination && required) {
        result += " ";
        if (hexadecimal) {
            constexpr char digits[] = "0123456789abcdef";
            for (size_t i = 0; i + 1 < required; ++i) {
                const auto byte = static_cast<unsigned char>(buffer[i]);
                result += digits[byte >> 4];
                result += digits[byte & 15];
            }
        } else {
            result += destination;
        }
    }
    return env->NewStringUTF(result.c_str());
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_postHudPanelRecord(JNIEnv*, jclass, jint id, jint kind, jint preset) {
    std::string title = "Record title";
    uint32_t color = 0xffeeeeeeU;
    std::string body = "Record body";
    if (preset == 1) {
        title = "Earlier";
        color = 0xffff3020U;
        for (int i = 0; i < 18; ++i) {
            body += " An earlier note with enough text to wrap across available lines.";
        }
    } else if (preset == 2) {
        title = "Latest";
        color = 0xff18f0f0U;
        body = "A short message";
    } else if (preset == 3) {
        // An empty title makes the marker the only colored glyph on the history row.
        title = "";
        color = 0xff18f090U;
        body = "A short message";
    } else if (preset == 4 || preset == 5) {
        // The nine default records and one marker record that follow use another 222 bytes.
        // The unsupported UTF-8 code point still occupies three batch slots.
        title = "\xe2\x98\x83";
        title.resize(preset == 4 ? 9771 : 9772, ' ');
        body.clear();
    } else if (preset >= 6 && preset <= 9) {
        constexpr struct {
            const char* title;
            uint32_t color;
        } probes[]{
            {"Latest", 0xffff3020U},
            {"???", 0x01ff3020U},
            {"\xe2\x98\x83" "\xe2\x98\x83" "\xe2\x98\x83", 0x01ff3020U},
            {"???", 0x00ff3020U},
        };
        const auto& probe = probes[preset - 6];
        title = probe.title;
        color = probe.color;
        body = ".";
    } else if (preset >= 10 && preset <= 12) {
        constexpr std::array<size_t, 3> body_lengths{1, 64, 65};
        title.clear();
        body.assign(body_lengths[preset - 10], 'A');
    } else if (preset == 13) {
        // An oversized title is refused as a whole, while bodies are wrapped before batching.
        title.assign(10000, 'A');
        body.clear();
    } else if (preset == 14 || preset == 15) {
        // The first glyph stays on screen as the blank quads reach and then wrap the index cycle.
        title = "B";
        title.resize(preset == 14 ? immediate_glyph_cycle : immediate_glyph_cycle + 1, ' ');
        color = 0xffff3020U;
        body = ".";
    }
    const OpenDripJvmHudPanelRecordV1 record{
        sizeof(record), static_cast<int32_t>(id), color, static_cast<uint8_t>(kind), 0,
        title.c_str(), body.c_str(),
    };
    return client.post_hud_panel_record ? client.post_hud_panel_record(&record) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_clearHudPanelRecords(JNIEnv*, jclass) {
    return client.clear_hud_panel_records ? client.clear_hud_panel_records() : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_dismissHudPanel(JNIEnv*, jclass) {
    return client.dismiss_hud_panel ? client.dismiss_hud_panel() : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_scrollHudPanel(JNIEnv*, jclass, jint delta) {
    return client.scroll_hud_panel ? client.scroll_hud_panel(delta) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudPanelTextScale(JNIEnv*, jclass, jfloat scale) {
    const int status = client.set_hud_panel_text_scale ? client.set_hud_panel_text_scale(scale) : OPENDRIP_NOT_STARTED;
    if (status == OPENDRIP_OK && graphics_mode == GraphicsMode::panel_history) {
        measure_panel_history_clip(scale);
    }
    return status;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudPanelHotkey(JNIEnv*, jclass, jint key) {
    return client.hud_panel_hotkey ? client.hud_panel_hotkey(static_cast<uint32_t>(key)) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_preparePanelWindow(JNIEnv*, jclass) {
    return prepare_window_messages() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_focusPanelWindow(JNIEnv*, jclass, jboolean primary) {
    const HWND window = primary ? input_window : inactive_window;
    if (!owned_window(window)) {
        return JNI_FALSE;
    }
    if (primary) {
        SetWindowTextW(window, L"OpenDrip WGL fixture");
    }
    return force_fixture_foreground(window) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_panelWindowHooked(JNIEnv*, jclass) {
    if (!owned_window(input_window)) {
        return JNI_FALSE;
    }
    const auto proc = GetWindowLongPtrW(input_window, GWLP_WNDPROC);
    return proc && proc != reinterpret_cast<LONG_PTR>(fixture_window_proc) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_sendPanelWindowMessage(
    JNIEnv*, jclass, jint msg, jint value, jboolean repeated) {
    const auto message = static_cast<UINT>(msg);
    const bool module33_probe = trace_module33_inputs && message == WM_MOUSEMOVE;
    if (!owned_window(input_window) || (!measured_window_message(message) && !module33_probe)) {
        return -1;
    }
    auto wparam = static_cast<WPARAM>(value);
    LPARAM lparam = module33_probe ? module33_probe_position : 1;
    if (message == WM_KEYDOWN || message == WM_KEYUP) {
        const UINT scan = MapVirtualKeyW(static_cast<UINT>(value), MAPVK_VK_TO_VSC);
        const UINT transition = message == WM_KEYUP ? 0xc0000000U : repeated ? 0x40000000U : 0U;
        lparam = static_cast<LPARAM>(1U | ((scan & 0xffU) << 16) | transition);
    } else if (message == WM_MOUSEWHEEL) {
        POINT point{60, 120};
        if (!ClientToScreen(input_window, &point)) {
            return -1;
        }
        wparam = MAKEWPARAM(0, static_cast<WORD>(value));
        lparam = MAKELPARAM(point.x, point.y);
    }
    const unsigned before = forwarded_window_messages;
    const auto result = SendMessageW(input_window, message, wparam, lparam);
    const unsigned forwarded = forwarded_window_messages - before;
    if (forwarded == 0 && result != fixture_forwarded) {
        return 0;
    }
    return forwarded == 1 && result == fixture_forwarded ? 1 : -1;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudInventoryHint(
    JNIEnv*, jclass, jint preset, jint hotbar_first, jint hotbar_second, jint inventory_first, jint inventory_second) {
    if (!client.hud_inventory_hint) {
        return OPENDRIP_NOT_STARTED;
    }
    if (preset == -1) {
        return client.hud_inventory_hint(nullptr);
    }
    static char first_label[sizeof(inventory_first_label)];
    static char second_label[sizeof(inventory_second_label)];
    std::memcpy(first_label, inventory_first_label, sizeof(first_label));
    std::memcpy(second_label, inventory_second_label, sizeof(second_label));
    const bool enabled = preset != 0;
    const OpenDripJvmHudInventoryHintV1 hint{
        preset == -2 ? 0U : static_cast<uint32_t>(sizeof(hint)), enabled,
        static_cast<int32_t>(hotbar_first), static_cast<int32_t>(hotbar_second),
        static_cast<int32_t>(inventory_first), static_cast<int32_t>(inventory_second),
        enabled && preset != -3 ? first_label : nullptr,
        enabled ? (preset == -4 ? "" : second_label) : nullptr,
    };
    const auto result = client.hud_inventory_hint(&hint);
    first_label[0] = '\0';
    second_label[0] = '\0';
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_watchHudInventory(JNIEnv*, jclass, jint preset) {
    if (!client.hud_inventory_watch) {
        return OPENDRIP_NOT_STARTED;
    }
    if (preset == -1) {
        return client.hud_inventory_watch(nullptr);
    }
    static constexpr char effect_substring[] = "healing";
    static char effect[sizeof(effect_substring)];
    static char first_label[sizeof(inventory_first_label)];
    static char second_label[sizeof(inventory_second_label)];
    std::memcpy(effect, effect_substring, sizeof(effect));
    std::memcpy(first_label, inventory_first_label, sizeof(first_label));
    std::memcpy(second_label, inventory_second_label, sizeof(second_label));
    const bool stew_only = preset == 2;
    const OpenDripJvmHudInventoryWatchV1 watch{
        preset == -2 ? 0U : static_cast<uint32_t>(sizeof(watch)),
        stew_only ? nullptr : effect,
        stew_only || preset == -3 ? nullptr : first_label,
        preset == -4 ? "" : second_label,
    };
    const auto result = client.hud_inventory_watch(&watch);
    effect[0] = '\0';
    first_label[0] = '\0';
    second_label[0] = '\0';
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudList(JNIEnv*, jclass, jint preset) {
    std::string name = "Status";
    if (preset == 6 || preset == 7) {
        // Leading spaces count toward the dispatch and keep the word at the right edge.
        name.insert(0, preset == 6 ? 50 : 51, ' ');
    }
    if (preset >= 8 && preset <= 10) {
        // Right alignment places the last glyph at the visible edge.
        name = "B";
        if (preset != 8) {
            name.insert(0, preset == 9 ? immediate_glyph_cycle - 1 : immediate_glyph_cycle, ' ');
        }
    }
    const bool oversized_text = preset == 5;
    const OpenDripHudModule module{1, 2, preset == 2 ? 1000U : 0U, preset != 2, !oversized_text,
                                   preset == -1 ? nullptr : name.c_str(), "Status panel", "OK", "K", 0xffff3333, 0};
    const OpenDripJvmHudListV1 list{sizeof(list), preset == 3 ? 4U : 0U, 1000, oversized_text ? 3276.8f : 1.0f,
                                   preset == 4, preset == 4, preset == 4, &module, preset == 0 ? 0U : 1U};
    return client.hud_list ? client.hud_list(&list) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudListCount(JNIEnv*, jclass, jint count) {
    constexpr std::array<const char*, 32> names{
        "Sprint Reset", "Auto Clicker", "Aim Assist", "Reach", "Velocity", "Backtrack", "Lag Range",
        "Anti Bot", "Auto Soup", "Auto Totem", "Fast Place", "Fast Break", "Chest Stealer", "Refill",
        "Timer", "Fake Lag", "Freelook", "Name Tags", "Player ESP", "Tracers", "Radar", "Bed Plates",
        "Fireball Warning", "Trajectories", "Chams", "Item ESP", "Target Indicator", "Right Clicker",
        "Bridge Assist", "Macros", "Teams", "Friends",
    };
    constexpr std::array<const char*, 4> suffixes{"1.00x", "Legit", "W-Tap", "0ms"};
    if (!client.hud_list) {
        return OPENDRIP_NOT_STARTED;
    }
    if (count < 0 || static_cast<std::size_t>(count) > names.size()) {
        return OPENDRIP_INVALID_ARGUMENT;
    }
    std::array<OpenDripHudModule, names.size()> modules{};
    for (std::size_t index = 0; index < static_cast<std::size_t>(count); ++index) {
        modules[index] = {static_cast<uint32_t>(index + 1), 2, 0, 1, 1, names[index], nullptr,
                          suffixes[index % suffixes.size()], "[K]", 0xffffffffU, 0xffaaaaaaU};
    }
    const OpenDripJvmHudListV1 list{sizeof(list), 0, 1000, 1.0f, 1, 1, 1, modules.data(),
                                    static_cast<std::size_t>(count)};
    return client.hud_list(&list);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudListLive(JNIEnv*, jclass, jint preset) {
    if (!client.hud_list_live) {
        return OPENDRIP_NOT_STARTED;
    }
    if (preset == -1) {
        return client.hud_list_live(nullptr);
    }

    const std::string alternate_name = "Catalog sprint";
    const OpenDripHudModule metadata[]{
        {preset == 3 ? 45U : 35U, 1, 1000, 0, 0, "S", alternate_name.c_str(), "W", "K", 0xffff3333U, 0},
        {preset == 4 ? 35U : 36U, 2, 1000, 1, 1, "Ghost", nullptr, nullptr, nullptr, 0, 0},
    };
    const bool with_metadata = preset > 0;
    const OpenDripJvmHudListV1 list{sizeof(list), preset == 2 ? 4U : 0U, 1000, 1.0f,
                                    with_metadata, with_metadata, with_metadata, with_metadata ? metadata : nullptr,
                                    with_metadata ? std::size(metadata) : 0U};
    return client.hud_list_live(&list);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudListDetails(
    JNIEnv* env, jclass, jint module_id, jint flags, jstring key, jstring suffix) {
    if (!client.hud_list_live) {
        return OPENDRIP_NOT_STARTED;
    }
    const auto key_text = key ? env->GetStringUTFChars(key, nullptr) : nullptr;
    if (key && !key_text) {
        return OPENDRIP_HOST_FAILURE;
    }
    const auto suffix_text = suffix ? env->GetStringUTFChars(suffix, nullptr) : nullptr;
    const OpenDripHudModule row{static_cast<uint32_t>(module_id), 0, 0, 0, 0, nullptr, nullptr,
                                suffix_text, key_text, 0, 0};
    const OpenDripJvmHudListV1 list{sizeof(list), 0, 1000, 1.4f, (flags & 1) != 0, (flags & 2) != 0,
                                    (flags & 4) != 0, &row, 1};
    const auto result = suffix && !suffix_text ? OPENDRIP_HOST_FAILURE : client.hud_list_live(&list);
    if (suffix_text) {
        env->ReleaseStringUTFChars(suffix, suffix_text);
    }
    if (key_text) {
        env->ReleaseStringUTFChars(key, key_text);
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudModuleKey(JNIEnv*, jclass, jint module_id, jint virtual_key) {
    return client.hud_module_key ? client.hud_module_key(static_cast<uint32_t>(module_id),
                                                        static_cast<uint32_t>(virtual_key)) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setMisplace(JNIEnv*, jclass, jint flags, jfloat minimum,
                                                           jfloat maximum) {
    const OpenDripJvmMisplaceV1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), minimum, maximum, (flags & 1) != 0,
    };
    return client.set_misplace ? client.set_misplace(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudRadar(
    JNIEnv*, jclass, jint preset, jint mode, jboolean fireballs, jfloat scale, jint radius) {
    const OpenDripJvmHudRadarV1 radar{
        preset == -2 ? 0U : static_cast<uint32_t>(sizeof(radar)), preset != 0, scale, radius, mode,
        fireballs != JNI_FALSE, 1, 0, 0, 1, 1, 0, 0, 0, 1,
    };
    return client.hud_radar ? client.hud_radar(preset == -1 ? nullptr : &radar) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudRadarPolicy(JNIEnv*, jclass, jint flags, jint id) {
    const OpenDripJvmHudRadarPolicyV1 policy{
        static_cast<uint32_t>(sizeof(policy)) - (flags == -2 ? 1U : 0U),
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0, (flags & 16) != 0,
        (flags & 32) != 0, static_cast<int32_t>(id), 0, 1, 1, 1, flags == -3 ? 2.0f : 0.5f, 0,
    };
    return client.hud_radar_policy ? client.hud_radar_policy(flags == -1 ? nullptr : &policy) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudRadarRoster(JNIEnv*, jclass, jint flags) {
    const OpenDripJvmHudRadarRosterV1 roster{
        sizeof(roster), (flags & 4) != 0, (flags & 1) != 0, (flags & 2) != 0,
        flags == -2 ? 2.0f : 1.0f, 0.0f, 1.0f,
    };
    return client.hud_radar_roster ? client.hud_radar_roster(flags == -1 ? nullptr : &roster) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudRadarRosterName(
    JNIEnv* env, jclass, jstring name, jboolean member) {
    if (!client.hud_radar_roster_name) {
        return OPENDRIP_NOT_STARTED;
    }
    const auto characters = name ? env->GetStringUTFChars(name, nullptr) : nullptr;
    const auto status = client.hud_radar_roster_name(characters, member);
    if (characters) {
        env->ReleaseStringUTFChars(name, characters);
    }
    return status;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setHudPlayerExclusions(JNIEnv*, jclass, jint flags) {
    const OpenDripJvmHudPlayerExclusionsV1 exclusions{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(exclusions)),
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0,
        (flags & 8) != 0, (flags & 16) != 0, (flags & 32) != 0,
    };
    return client.hud_player_exclusions
        ? client.hud_player_exclusions(flags == -1 ? nullptr : &exclusions) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setFireballWarning(
    JNIEnv*, jclass, jint mode, jboolean label, jboolean enabled, jfloat scale, jfloat distance, jboolean empty_caption) {
    const OpenDripJvmHudFireballWarningV1 warning{
        sizeof(warning), enabled, mode, label, 1.0f, 0.0f, 0.0f, scale, distance, empty_caption ? "" : "Incoming",
    };
    return client.fireball_warning ? client.fireball_warning(&warning) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setBedLabels(JNIEnv*, jclass, jint mode, jint padding) {
    // Mode 3 isolates a single glyph for the index boundary check.
    std::string text = mode == 3 ? "B" : "Bed";
    if (padding < 0) {
        text.clear();
    } else if (padding > 0) {
        text.insert(0, static_cast<std::size_t>(padding), ' ');
        text.append(static_cast<std::size_t>(padding), ' ');
    }
    const OpenDripJvmHudBedLabelsV1 labels{
        mode == 2 ? 0U : static_cast<uint32_t>(sizeof(labels)), 1, mode == 1, text.c_str(),
    };
    return client.bed_labels ? client.bed_labels(mode < 0 ? nullptr : &labels) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setDroppedItems(
    JNIEnv*, jclass, jint enabled, jint box_mode, jint range, jboolean allow_axe,
    jint effect_mode, jfloat strength, jint categories) {
    OpenDripJvmDroppedItemsV1 settings{
        enabled == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)),
        enabled == 1, box_mode, range, allow_axe, effect_mode, strength,
        {{categories & 1, 1, 0, 0}, {(categories >> 1) & 1, 0, 1, 0}, {}, {}, {},
         {(categories >> 5) & 1, 0, 0, 1}, {(categories >> 6) & 1, 1, 1, 1}},
    };
    return client.dropped_items ? client.dropped_items(enabled == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setBlockHighlights(
    JNIEnv*, jclass, jint enabled, jint box_mode, jint chunk_span, jint effect_mode, jfloat strength, jboolean validate) {
    OpenDripJvmBlockHighlightsV1 settings{
        enabled == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), enabled == 1, 0, box_mode, chunk_span,
        effect_mode, 1.0f, strength, validate, {},
    };
    settings.colors[OPENDRIP_BLOCK_HIGHLIGHT_BED] = {1, 1, 0, 0};
    settings.colors[OPENDRIP_BLOCK_HIGHLIGHT_OBSIDIAN] = {1, 0, 0, 1};
    return client.block_highlights ? client.block_highlights(enabled == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_droppedItemPixels(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(dropped_item_pixels.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, dropped_item_pixels.data());
    }
    return result;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_seedDroppedItemDepth(
    JNIEnv*, jclass, jboolean tail_clear, jdouble terminal_clear) {
    dropped_item_depth_write = tail_clear == JNI_FALSE;
    dropped_terminal_clear = terminal_clear;
    glDepthMask(GL_TRUE);
    glClearDepth(0.25);
    glDisable(GL_SCISSOR_TEST);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST);
    glDepthMask(dropped_item_depth_write ? GL_TRUE : GL_FALSE);
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_enableDroppedItemDepthWrite(JNIEnv*, jclass) {
    dropped_item_depth_write = true;
    glDepthMask(GL_TRUE);
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_seedDroppedItemAlpha(JNIEnv*, jclass, jboolean enabled) {
    DroppedItemAlphaProbe probe{glIsEnabled(GL_ALPHA_TEST), 0, 0.0f};
    glGetIntegerv(GL_ALPHA_TEST_FUNC, &probe.comparison);
    glGetFloatv(GL_ALPHA_TEST_REF, &probe.reference);
    dropped_item_alpha_probe = probe;
    glAlphaFunc(GL_NEVER, 0.25f);
    (enabled ? glEnable : glDisable)(GL_ALPHA_TEST);
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_worldViewportProbe(JNIEnv*, jclass, jboolean seed) {
    using Framebuffers = void (APIENTRY*)(GLsizei, GLuint*);
    using DeleteFramebuffers = void (APIENTRY*)(GLsizei, const GLuint*);
    using BindFramebuffer = void (APIENTRY*)(GLenum, GLuint);
    const auto bind = reinterpret_cast<BindFramebuffer>(reinterpret_cast<void*>(wglGetProcAddress("glBindFramebuffer")));
    constexpr GLenum read_framebuffer = 0x8ca8;
    constexpr GLenum read_binding = 0x8caa;
    constexpr GLenum draw_binding = 0x8ca6;
    if (seed) {
        const auto generate = reinterpret_cast<Framebuffers>(
            reinterpret_cast<void*>(wglGetProcAddress("glGenFramebuffers")));
        if (!bind || !generate) {
            return JNI_FALSE;
        }
        generate(1, &world_read_framebuffer);
        bind(read_framebuffer, world_read_framebuffer);
        const auto [x, y, w, h] = world_subviewport;
        glViewport(x, y, w, h);
        inspect_world_subviewport = true;
        return world_read_framebuffer != 0 && glGetError() == GL_NO_ERROR;
    }
    const auto remove = reinterpret_cast<DeleteFramebuffers>(
        reinterpret_cast<void*>(wglGetProcAddress("glDeleteFramebuffers")));
    if (!bind || !remove || !world_read_framebuffer) {
        return JNI_FALSE;
    }
    GLint read = 0, draw = 0;
    std::array<GLint, 4> viewport{};
    glGetIntegerv(read_binding, &read);
    glGetIntegerv(draw_binding, &draw);
    glGetIntegerv(GL_VIEWPORT, viewport.data());
    bind(read_framebuffer, 0);
    remove(1, &world_read_framebuffer);
    const bool restored = static_cast<GLuint>(read) == world_read_framebuffer && draw == 0 && viewport == world_subviewport;
    world_read_framebuffer = 0;
    return restored && glGetError() == GL_NO_ERROR;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_beginWorldFramebufferProbe(
    JNIEnv*, jclass, jboolean depth_write, jint stencil_function) {
    using Generate = void (APIENTRY*)(GLsizei, GLuint*);
    using Attach = void (APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint);
    using Check = GLenum (APIENTRY*)(GLenum);
    const auto bind = reinterpret_cast<WorldFramebufferProbe::Bind>(
        reinterpret_cast<void*>(wglGetProcAddress("glBindFramebuffer")));
    const auto remove = reinterpret_cast<WorldFramebufferProbe::Delete>(
        reinterpret_cast<void*>(wglGetProcAddress("glDeleteFramebuffers")));
    const auto generate = reinterpret_cast<Generate>(reinterpret_cast<void*>(wglGetProcAddress("glGenFramebuffers")));
    const auto attach = reinterpret_cast<Attach>(reinterpret_cast<void*>(wglGetProcAddress("glFramebufferTexture2D")));
    const auto check = reinterpret_cast<Check>(reinterpret_cast<void*>(wglGetProcAddress("glCheckFramebufferStatus")));
    if (world_framebuffer_probe || !bind || !remove || !generate || !attach || !check) {
        return 0;
    }
    constexpr GLenum target = 0x8d40;
    constexpr GLenum color_attachment = 0x8ce0;
    constexpr GLenum depth_attachment = 0x8d00;
    constexpr GLenum depth_stencil_attachment = 0x821a;
    constexpr GLenum depth_stencil_format = 0x84f9;
    constexpr GLenum unsigned_int_24_8 = 0x84fa;
    constexpr GLint depth24_stencil8 = 0x88f0;
    WorldFramebufferProbe probe{bind, remove};
    if (stencil_function) {
        probe.stencil = WorldStencilProbe::begin();
        if (!probe.stencil) {
            return 0;
        }
        probe.stencil->expected = {{{stencil_function, 0x21, 0x6f, 0x3c, GL_KEEP, GL_INCR, GL_REPLACE},
                                    {stencil_function, 0x74, 0x93, 0x5a, GL_ZERO, GL_DECR, GL_INVERT}}};
    }
    glGetIntegerv(0x8ca6, &probe.host_draw);
    glGetIntegerv(0x8caa, &probe.host_read);
    glGetDoublev(GL_DEPTH_CLEAR_VALUE, &probe.host_clear_depth);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &probe.host_write);
    probe.probe_write = depth_write ? GL_TRUE : GL_FALSE;
    GLint texture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    std::array<GLboolean, 4> color_mask{};
    glGetBooleanv(GL_COLOR_WRITEMASK, color_mask.data());
    std::array<GLfloat, 4> clear_color{};
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clear_color.data());
    const bool scissor = glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE;
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.f, 0.f, 0.f, 0.f);
    glClearDepth(0.25);
    glDepthMask(GL_TRUE);
    GLbitfield clear_bits = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT;
    if (probe.stencil) {
        glClearStencil(0x56);
        glStencilMask(0xff);
        clear_bits |= GL_STENCIL_BUFFER_BIT;
    }

    generate(static_cast<GLsizei>(probe.framebuffers.size()), probe.framebuffers.data());
    glGenTextures(static_cast<GLsizei>(probe.textures.size()), probe.textures.data());
    const auto attach_texture = [&](GLuint name, GLint storage, GLenum format, GLenum type, GLenum point) {
        glBindTexture(GL_TEXTURE_2D, name);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, storage, width, warning_height, 0, format, type, nullptr);
        attach(target, point, GL_TEXTURE_2D, name, 0);
    };
    bool complete = true;
    for (std::size_t index = 0; index < probe.framebuffers.size(); ++index) {
        if (!probe.framebuffers[index] || !probe.textures[2 * index] || !probe.textures[2 * index + 1]) {
            complete = false;
            break;
        }
        bind(target, probe.framebuffers[index]);
        attach_texture(probe.textures[2 * index], GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, color_attachment);
        if (probe.stencil) {
            attach_texture(probe.textures[2 * index + 1], depth24_stencil8, depth_stencil_format,
                           unsigned_int_24_8, depth_stencil_attachment);
        } else {
            attach_texture(probe.textures[2 * index + 1], 0x81a6, GL_DEPTH_COMPONENT, GL_FLOAT, depth_attachment);
        }
        glDrawBuffer(color_attachment);
        glReadBuffer(color_attachment);
        if (check(target) != 0x8cd5) {
            complete = false;
            break;
        }
        glClear(clear_bits);
    }
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture));
    glColorMask(color_mask[0], color_mask[1], color_mask[2], color_mask[3]);
    glClearColor(clear_color[0], clear_color[1], clear_color[2], clear_color[3]);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    if (!complete || glGetError() != GL_NO_ERROR) {
        probe.finish();
        return 0;
    }
    bind(0x8ca9, probe.framebuffers[0]);
    bind(0x8ca8, probe.framebuffers[2]);
    glClearDepth(0.625);
    glDepthMask(probe.probe_write);
    if (probe.stencil) {
        probe.stencil->apply(probe.stencil->expected);
        glEnable(GL_STENCIL_TEST);
    }
    glDisable(GL_CULL_FACE);
    world_framebuffer_probe = probe;
    return static_cast<jint>(probe.framebuffers[1]);
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_endWorldFramebufferProbe(JNIEnv* env, jclass, jboolean cull_cached) {
    if (!world_framebuffer_probe) {
        return nullptr;
    }
    const auto probe = *world_framebuffer_probe;
    world_framebuffer_probe.reset();
    GLint draw = 0, read = 0;
    GLboolean write = GL_FALSE;
    glGetIntegerv(0x8ca6, &draw);
    glGetIntegerv(0x8caa, &read);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &write);
    std::array<jint, 15> result{};
    result[0] = static_cast<GLuint>(draw) == probe.framebuffers[0] &&
                static_cast<GLuint>(read) == probe.framebuffers[2] && write == probe.probe_write;
    if (probe.stencil) {
        GLint stencil_clear = 0;
        glGetIntegerv(GL_STENCIL_CLEAR_VALUE, &stencil_clear);
        result[0] = result[0] && glIsEnabled(GL_STENCIL_TEST) == GL_TRUE && stencil_clear == 0x56 &&
                    WorldStencilProbe::capture() == probe.stencil->expected;
    }
    std::array<GLubyte, width * warning_height * 4> pixels{};
    const auto depth_at = [](GLint x, GLint y) {
        GLfloat depth = 0.f;
        glReadPixels(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
        return static_cast<jint>(std::lround(depth * 1000.f));
    };
    for (std::size_t index = 0; index < probe.framebuffers.size(); ++index) {
        probe.bind(0x8ca8, probe.framebuffers[index]);
        glReadPixels(0, 0, width, warning_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        const auto offset = 1 + index * 4;
        for (std::size_t pixel = 0; pixel < pixels.size(); pixel += 4) {
            result[offset] += pixels[pixel] > pixels[pixel + 1] + 10 && pixels[pixel] > pixels[pixel + 2] + 10;
            result[offset + 1] += pixels[pixel + 1] > pixels[pixel] + 10 && pixels[pixel + 1] > pixels[pixel + 2] + 10;
        }
        result[offset + 2] = depth_at(width / 2, warning_height / 2);
        result[offset + 3] = depth_at(0, 0);
    }
    result[13] = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
    result[14] = cull_cached == JNI_TRUE;
    probe.finish();
    if (glGetError() != GL_NO_ERROR) {
        result.fill(-1);
    }
    const auto length = static_cast<jsize>(result.size());
    const auto array = env->NewIntArray(length);
    if (array) {
        env->SetIntArrayRegion(array, 0, length, result.data());
    }
    return array;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_trajectoryPixelsOutsideViewport(JNIEnv*, jclass) {
    return trajectory_outside_viewport;
}

void set_glyph_blend_equation(GLenum equation) {
    using BlendEquation = void(APIENTRY*)(GLenum);
    const auto set = reinterpret_cast<BlendEquation>(reinterpret_cast<void*>(wglGetProcAddress("glBlendEquation")));
    if (set) {
        set(equation);
    }
    expected_glyph_blend_equation = equation;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_seedWorldGlyphState(JNIEnv*, jclass, jboolean winding) {
    if (winding) {
        glFrontFace(GL_CCW);
        inspect_glyph_winding = true;
    } else {
        set_glyph_blend_equation(glyph_blend_reverse_subtract);
    }
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_seedWorldRasterizerDiscard(JNIEnv*, jclass) {
    glEnable(rasterizer_discard);
    expect_world_rasterizer_discard = true;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setTrajectory(JNIEnv*, jclass, jint flags) {
    const bool green_fireball = (flags & 2048) != 0;
    const OpenDripJvmTrajectoryV1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)),
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0, (flags & 16) != 0,
        (flags & 32) != 0, (flags & 64) != 0, (flags & 128) != 0,
        (flags & 256) != 0, (flags & 512) != 0, (flags & 1024) != 0,
        1, 0, 0, 1, 0, 0, {1, 0, 0}, {green_fireball ? 0.0f : 1.0f, green_fireball ? 1.0f : 0.0f, 0}, {1, 0, 0},
    };
    return client.trajectory ? client.trajectory(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setTrajectoryPalette(JNIEnv*, jclass, jint preset) {
    const OpenDripJvmTrajectoryPaletteV1 palette{
        preset == -2 ? 0U : static_cast<uint32_t>(sizeof(palette)), {1, 0, 0}, {1, 0, 0}, {1, 0, 1},
    };
    return client.trajectory_palette ? client.trajectory_palette(preset == -1 ? nullptr : &palette)
                                     : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setAssociatedMarker(JNIEnv*, jclass, jint mode) {
    const OpenDripJvmAssociatedMarkerV1 marker{
        mode == -2 ? 0U : static_cast<uint32_t>(sizeof(marker)), static_cast<int32_t>(mode), 1,
    };
    return client.associated_marker ? client.associated_marker(mode == -1 ? nullptr : &marker) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setTrackedAssociation(JNIEnv*, jclass, jint mode) {
    OpenDripJvmTrackedAssociationV1 settings{};
    settings.size = sizeof(settings);
    settings.enabled = 1;
    settings.target_mode = mode >= 4 ? 0 : mode;
    settings.require_held_item = mode == 4 || mode == 5;
    settings.allow_axe = mode == 5;
    settings.require_attack = mode == 6 || mode == 7;
    settings.pause_on_block_hit = mode == 7;
    settings.range = 12;
    settings.angular_limit = 360;
    return client.tracked_association ? client.tracked_association(mode == -1 ? nullptr : &settings)
                                      : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setTrackedActivity(JNIEnv*, jclass, jlong millis) {
    return client.set_secondary_activity_time ? client.set_secondary_activity_time(static_cast<uint64_t>(millis))
                                              : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setTrackedTurn(JNIEnv*, jclass, jint mode) {
    OpenDripJvmTrackedAssociationTurnV1 settings{sizeof(settings), mode, 9.0f, 7.0f, 0.25f, 1, 1};
    if (mode == -2) {
        settings.horizontal_speed = std::numeric_limits<float>::quiet_NaN();
    }
    return client.tracked_association_turn ? client.tracked_association_turn(mode == -1 ? nullptr : &settings)
                                           : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setViewOverride(JNIEnv*, jclass, jint key, jboolean clamp) {
    const OpenDripJvmViewOverrideV1 settings{sizeof(settings), static_cast<uint32_t>(key), clamp};
    return client.view_override ? client.view_override(key == 0 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setViewDistance(
    JNIEnv*, jclass, jboolean enabled, jfloat multiplier, jboolean wheel, jboolean bypass) {
    const OpenDripJvmViewDistanceV1 settings{sizeof(settings), multiplier, wheel, bypass};
    return client.view_distance ? client.view_distance(enabled ? &settings : nullptr) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setSecondaryAssociation(JNIEnv*, jclass, jint cooldown, jboolean wait) {
    OpenDripJvmSecondaryAssociationV1 settings{};
    settings.size = sizeof(settings);
    settings.enabled = 1;
    settings.minimum_cooldown_percent = static_cast<float>(cooldown);
    settings.use_reach = 1;
    settings.reach = 8;
    settings.wait_for_descent = wait;
    return client.secondary_association ? client.secondary_association(cooldown == -1 ? nullptr : &settings)
                                        : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setSecondaryWindowActions(JNIEnv*, jclass, jint enabled) {
    return client.secondary_window_actions ? client.secondary_window_actions(enabled) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_resetSecondaryWindowEvents(JNIEnv*, jclass, jint delay) {
    trace_secondary_clicks = true;
    secondary_click_fields = 0;
    secondary_down_callback_delay = static_cast<DWORD>(std::clamp(delay, 0, 250));
}

extern "C" JNIEXPORT jlongArray JNICALL Java_Fixture_secondaryWindowEvents(JNIEnv* env, jclass, jboolean pump) {
    if (pump && owned_window(input_window)) {
        MSG message{};
        while (PeekMessageW(&message, input_window, WM_LBUTTONDOWN, WM_LBUTTONUP, PM_REMOVE)) {
            DispatchMessageW(&message);
        }
    }
    const auto result = env->NewLongArray(secondary_click_fields);
    if (result) {
        env->SetLongArrayRegion(result, 0, secondary_click_fields, secondary_clicks.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setReachRange(JNIEnv*, jclass, jboolean enabled, jfloat minimum,
                                                             jfloat maximum) {
    const OpenDripJvmReachRangeV1 settings{sizeof(settings), JNI_TRUE, minimum, maximum};
    return client.set_reach_range ? client.set_reach_range(enabled ? &settings : nullptr) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setReachHistory(JNIEnv*, jclass, jint length, jint effect,
                                                               jboolean blue) {
    OpenDripJvmReachHistoryV1 settings{};
    settings.size = sizeof(settings);
    settings.history_length = length;
    settings.effect_mode = effect;
    settings.show_trail = JNI_TRUE;
    settings.exclude_listed = JNI_TRUE;
    settings.red = 1.0f;
    settings.blue = blue ? 1.0f : 0.0f;
    return client.set_reach_history ? client.set_reach_history(&settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setReachHit(JNIEnv*, jclass, jint flags, jint combo_limit,
                                                           jfloat bounds_expansion) {
    const OpenDripJvmReachHitV1 settings{
        sizeof(settings), combo_limit, bounds_expansion,
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0, (flags & 16) != 0,
    };
    return client.set_reach_hit ? client.set_reach_hit(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setFastBreak(JNIEnv*, jclass, jint flags, jint delay, jfloat multiplier) {
    const OpenDripJvmFastBreakV1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), delay, multiplier,
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0,
    };
    return client.set_fast_break ? client.set_fast_break(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setFastPlace(JNIEnv*, jclass, jint flags, jint delay) {
    const OpenDripJvmFastPlaceV1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), delay, (flags & 1) != 0,
    };
    return client.set_fast_place ? client.set_fast_place(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule28(JNIEnv*, jclass, jint flags) {
    const OpenDripJvmModule28V1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), (flags & 1) != 0,
        (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0,
    };
    return client.set_module28 ? client.set_module28(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule38(JNIEnv*, jclass, jint flags, jint mode, jfloat percent) {
    const OpenDripJvmModule38V1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), mode, 100.0f, percent, percent,
        100.0f, 100.0f, 0, (flags & 1) != 0, (flags & 4) != 0, (flags & 8) != 0,
        (flags & 2) != 0, 0, (flags & 16) != 0,
    };
    return client.set_module38 ? client.set_module38(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule44(JNIEnv*, jclass, jint flags, jint hurt_threshold) {
    const OpenDripJvmModule44V1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), hurt_threshold, (flags & 1) != 0, (flags & 2) != 0,
    };
    return client.set_module44 ? client.set_module44(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule7(JNIEnv*, jclass, jint flags, jint mode, jint right_mode,
                                                          jfloat rate) {
    const OpenDripJvmModule7V1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), mode, right_mode, rate, rate,
        (flags & 1) != 0, 0, (flags & 2) != 0, 0, (flags & 8) != 0, 0, 0, (flags & 4) != 0, 0,
    };
    return client.set_module7 ? client.set_module7(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_module7PhysicalMouse(JNIEnv*, jclass, jboolean down) {
    return inject_fixture_mouse(false, down != JNI_FALSE) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_module34PhysicalMouse(JNIEnv*, jclass, jboolean down) {
    return inject_fixture_mouse(true, down != JNI_FALSE) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule34(JNIEnv*, jclass, jint flags, jint delay, jfloat rate) {
    const OpenDripJvmModule34V1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), rate, delay,
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0, (flags & 16) != 0, (flags & 32) != 0,
    };
    return client.set_module34 ? client.set_module34(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_module7MouseMessages(JNIEnv* env, jclass) {
    std::array<jint, 128> codes{};
    jsize count = 0;
    MSG message{};
    while (input_window && PeekMessageW(&message, input_window, WM_LBUTTONDOWN, WM_RBUTTONUP, PM_REMOVE)) {
        const bool left = message.message == WM_LBUTTONDOWN || message.message == WM_LBUTTONUP;
        if (message.wParam == (left ? VK_LBUTTON : VK_RBUTTON) && static_cast<size_t>(count) < codes.size()) {
            codes[count++] = static_cast<jint>(message.message);
        }
        DispatchMessageW(&message);
    }
    const auto result = env->NewIntArray(count);
    if (result && count) {
        env->SetIntArrayRegion(result, 0, count, codes.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule37(JNIEnv*, jclass, jint flags, jint key, jint interval,
                                                           jfloat factor) {
    const OpenDripJvmModule37V1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), key, interval, factor,
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0, (flags & 16) != 0,
    };
    return client.set_module37 ? client.set_module37(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule35(JNIEnv*, jclass, jint enabled) {
    const OpenDripJvmModule35V1 settings{enabled == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), enabled != 0};
    return client.set_module35 ? client.set_module35(enabled == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule36(JNIEnv*, jclass, jint flags, jfloat range,
                                                            jint interval_ticks, jint activation_key) {
    const OpenDripJvmModule36V1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), range, interval_ticks, activation_key,
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0,
        (flags & 16) != 0, (flags & 32) != 0, (flags & 64) != 0,
    };
    return client.set_module36 ? client.set_module36(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule1(JNIEnv*, jclass, jint flags, jint mode, jint delay,
                                                          jint duration) {
    const OpenDripJvmModule1V1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), mode, delay, duration,
        (flags & 1) != 0, (flags & 2) != 0,
    };
    return client.set_module1 ? client.set_module1(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_module1WindowKey(JNIEnv*, jclass, jboolean down) {
    trace_module1_keys = true;
    return inject_module1_key(down != JNI_FALSE) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_module1WindowKeys(JNIEnv* env, jclass) {
    if (!owned_window(input_window)) {
        return nullptr;
    }
    MSG message{};
    while (PeekMessageW(&message, input_window, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE)) {
        DispatchMessageW(&message);
    }
    const auto result = env->NewIntArray(module1_key_event_count);
    if (result) {
        env->SetIntArrayRegion(result, 0, module1_key_event_count, module1_key_events.data());
    }
    module1_key_event_count = 0;
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule13(JNIEnv*, jclass, jint flags, jint mode, jint delay,
                                                            jfloat edge_distance) {
    const OpenDripJvmModule13V1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), mode, delay, edge_distance,
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0,
    };
    return client.set_module13 ? client.set_module13(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule26(JNIEnv* env, jclass, jint flags, jint health,
                                                            jstring effect) {
    if (!client.set_module26) {
        return OPENDRIP_NOT_STARTED;
    }
    const auto substring = effect ? env->GetStringUTFChars(effect, nullptr) : nullptr;
    if (effect && !substring) {
        return OPENDRIP_HOST_FAILURE;
    }
    const OpenDripJvmModule26V1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), (flags & 1) != 0,
        {'A', (flags & 2) ? 'A' : 'B', 'C', 'D', 'E', 'F'}, 100, health, substring,
    };
    const auto result = client.set_module26(flags == -1 ? nullptr : &settings);
    if (substring) {
        env->ReleaseStringUTFChars(effect, substring);
    }
    return result;
}

extern "C" JNIEXPORT jlongArray JNICALL Java_Fixture_windowBindingMessages(JNIEnv* env, jclass) {
    const auto count = static_cast<jsize>(forwarded_binding.size());
    const auto result = env->NewLongArray(count);
    if (result) {
        env->SetLongArrayRegion(result, 0, count, forwarded_binding.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule33Refill(
    JNIEnv* env, jclass, jint flags, jint trigger, jint mode, jint speed, jstring effect) {
    if (!client.set_module33_refill) {
        return OPENDRIP_NOT_STARTED;
    }
    const auto substring = effect ? env->GetStringUTFChars(effect, nullptr) : nullptr;
    if (effect && !substring) {
        return OPENDRIP_HOST_FAILURE;
    }
    const OpenDripJvmModule33RefillV1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), trigger, mode, speed,
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0, (flags & 16) != 0, substring,
    };
    const auto result = client.set_module33_refill(flags == -1 ? nullptr : &settings);
    if (substring) {
        env->ReleaseStringUTFChars(effect, substring);
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_module33WindowInputs(JNIEnv* env, jclass, jboolean reset) {
    if (owned_window(input_window)) {
        if (reset) {
            // Inventory pulses must reach the fixture without desktop IME composition.
            ImmAssociateContextEx(input_window, nullptr, 0);
            if (GetForegroundWindow() == input_window) {
                SetFocus(input_window);
            }
        }
        MSG message{};
        while (PeekMessageW(&message, input_window, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE)) {
            DispatchMessageW(&message);
        }
    }
    if (reset) {
        trace_module33_inputs = true;
        module33_inputs = {};
    }
    module33_inputs[8] = GetAsyncKeyState(VK_LSHIFT) < 0;
    const auto count = static_cast<jsize>(module33_inputs.size());
    const auto result = env->NewIntArray(count);
    if (result) {
        env->SetIntArrayRegion(result, 0, count, module33_inputs.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule15Transfer(
    JNIEnv* env, jclass, jint flags, jint speed, jint block_limit, jint other_limit, jstring title_a, jstring title_b) {
    if (!client.set_module15_transfer) {
        return OPENDRIP_NOT_STARTED;
    }
    const auto first = title_a ? env->GetStringUTFChars(title_a, nullptr) : nullptr;
    if (title_a && !first) {
        return OPENDRIP_HOST_FAILURE;
    }
    const auto second = title_b ? env->GetStringUTFChars(title_b, nullptr) : nullptr;
    const OpenDripJvmModule15TransferV1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), speed, block_limit, other_limit,
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0, first, second,
    };
    const auto result = title_b && !second ? OPENDRIP_HOST_FAILURE
                                         : client.set_module15_transfer(flags == -1 ? nullptr : &settings);
    if (second) {
        env->ReleaseStringUTFChars(title_b, second);
    }
    if (first) {
        env->ReleaseStringUTFChars(title_a, first);
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setBlockingAxe(JNIEnv*, jclass, jint flags) {
    const OpenDripJvmBlockingAxeV1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)),
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0,
    };
    return client.blocking_axe ? client.blocking_axe(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setBlockingAxeBuckets(JNIEnv*, jclass, jint flags, jfloat setting) {
    const OpenDripJvmBlockingAxeBucketsV1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), (flags & 1) != 0, (flags & 2) != 0, setting,
    };
    return client.blocking_axe_buckets ? client.blocking_axe_buckets(flags == -1 ? nullptr : &settings)
                                       : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setBlockingAxeSelection(JNIEnv*, jclass, jint flags, jint mining_ticks) {
    const OpenDripJvmBlockingAxeSelectionV1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)),
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, mining_ticks,
    };
    return client.blocking_axe_selection ? client.blocking_axe_selection(flags == -1 ? nullptr : &settings)
                                          : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setBlockingAxeHold(JNIEnv*, jclass, jint enabled, jint duration_ms) {
    const OpenDripJvmBlockingAxeHoldV1 settings{
        enabled == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)), enabled == 1, duration_ms,
    };
    return client.blocking_axe_hold ? client.blocking_axe_hold(enabled == -1 ? nullptr : &settings)
                                    : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setMushroomStew(
    JNIEnv*, jclass, jint flags, jint mode, jint key, jint health_threshold, jint delay_ticks) {
    const OpenDripJvmMushroomStewV1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)),
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, mode, key, health_threshold, delay_ticks,
    };
    return client.mushroom_stew ? client.mushroom_stew(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setOffhandTotem(
    JNIEnv*, jclass, jint flags, jint health_threshold, jint delay_ms) {
    const OpenDripJvmOffhandTotemV1 settings{
        flags == -2 ? 0U : static_cast<uint32_t>(sizeof(settings)),
        (flags & 1) != 0, (flags & 2) != 0, health_threshold, delay_ms,
    };
    return client.offhand_totem ? client.offhand_totem(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_pumpFixtureRightButton(JNIEnv*, jclass) {
    if (!owned_window(input_window)) {
        return -1;
    }
    MSG message{};
    jint count = 0;
    while (PeekMessageW(&message, input_window, WM_RBUTTONDOWN, WM_RBUTTONUP, PM_REMOVE)) {
        if (message.wParam != MK_RBUTTON) {
            return -2;
        }
        DispatchMessageW(&message);
        ++count;
    }
    return count;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_bucketMouseCounts(JNIEnv* env, jclass) {
    const std::array counts{static_cast<jint>(forwarded_use_presses), static_cast<jint>(forwarded_use_releases)};
    const auto result = env->NewIntArray(static_cast<jsize>(counts.size()));
    if (result) {
        env->SetIntArrayRegion(result, 0, static_cast<jsize>(counts.size()), counts.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule39(JNIEnv*, jclass, jint key, jint post_use_delay) {
    const OpenDripJvmModule39V1 settings{sizeof(settings), 1, static_cast<uint32_t>(key), 0, 0, 1, 5.0f, 0,
                                          post_use_delay};
    return client.module39 ? client.module39(key == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPlayerSkeleton(
    JNIEnv*, jclass, jint effect, jint distance, jboolean show_invisible, jboolean gpu_overrides_only) {
    const OpenDripJvmPlayerSkeletonV1 settings{sizeof(settings), distance, effect, 1, show_invisible, 0,
                                               gpu_overrides_only,
                                               1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f};
    return client.player_skeleton ? client.player_skeleton(effect == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPlayerSkeletonV2(
    JNIEnv*, jclass, jint effect, jint distance, jboolean show_invisible, jboolean fixed_gpu_rgb) {
    const OpenDripJvmPlayerSkeletonV2 settings{sizeof(settings), distance, effect, 1, show_invisible,
                                               0, fixed_gpu_rgb, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    return client.player_skeleton_v2 ? client.player_skeleton_v2(effect == -1 ? nullptr : &settings)
                                     : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPlayerBoxes(
    JNIEnv*, jclass, jint mode, jint effect, jboolean show_invisible, jboolean fixed_rgb) {
    const OpenDripJvmPlayerBoxesV1 settings{sizeof(settings), mode, effect, 8, 1.0f, 0.0f, 0.0f,
                                            1.0f, 1.0f, 1, show_invisible, 0, fixed_rgb};
    return client.player_boxes ? client.player_boxes(mode == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPlayerModel(
    JNIEnv*, jclass, jint mode, jint distance, jboolean show_invisible, jboolean fixed_rgb, jfloat strength) {
    const OpenDripJvmPlayerModelV1 settings{sizeof(settings), distance, 1.0f, 0.0f, 0.0f, 1.0f, strength,
                                            1, show_invisible, 0, fixed_rgb, mode == 1};
    return client.player_model ? client.player_model(mode == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPlayerTags(JNIEnv*, jclass, jint flags, jint range) {
    const OpenDripJvmPlayerTagsV1 settings{flags == -2 ? 0u : static_cast<uint32_t>(sizeof(settings)),
        range, 1.f, 0.f, 0.f, 1, (flags & 1) != 0, 0, (flags & 2) != 0, (flags & 4) != 0,
        (flags & 8) != 0, (flags & 16) != 0, (flags & 32) != 0, (flags & 64) != 0};
    return client.player_tags ? client.player_tags(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPlayerTagEquipment(JNIEnv*, jclass, jint flags) {
    const OpenDripJvmPlayerTagEquipmentV1 settings{flags == -2 ? 0u : static_cast<uint32_t>(sizeof(settings)),
                                                   (flags & 1) != 0, (flags & 2) != 0};
    return client.player_tag_equipment ? client.player_tag_equipment(flags == -1 ? nullptr : &settings)
                                       : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPlayerTagEquipmentV2(JNIEnv*, jclass, jint flags) {
    const OpenDripJvmPlayerTagEquipmentV2 settings{flags == -2 ? 0u : static_cast<uint32_t>(sizeof(settings)),
                                                  (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0};
    return client.player_tag_equipment_v2 ? client.player_tag_equipment_v2(flags == -1 ? nullptr : &settings)
                                          : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPlayerScreenEquipment(JNIEnv*, jclass, jint flags, jint distance) {
    const OpenDripJvmPlayerScreenEquipmentV1 settings{flags == -2 ? 0u : static_cast<uint32_t>(sizeof(settings)),
        distance, (flags & 1) != 0, (flags & 16) != 0, (flags & 32) != 0,
        (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0};
    return client.player_screen_equipment ? client.player_screen_equipment(flags == -1 ? nullptr : &settings)
                                          : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPlayerScreenOverlay(
    JNIEnv*, jclass, jint flags, jint distance, jfloat rounding) {
    const OpenDripJvmPlayerScreenOverlayV1 settings{flags == -2 ? 0u : static_cast<uint32_t>(sizeof(settings)),
        distance, rounding, (flags & 1) != 0, (flags & 16) != 0, (flags & 32) != 0,
        (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0, (flags & 64) != 0};
    return client.player_screen_overlay ? client.player_screen_overlay(flags == -1 ? nullptr : &settings)
                                        : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPlayerScreenOverlayV2(
    JNIEnv*, jclass, jint flags, jint distance, jint mode, jfloat rounding, jfloat outline,
    jfloat red, jfloat green, jfloat blue) {
    const OpenDripJvmPlayerScreenOverlayV2 settings{flags == -2 ? 0u : static_cast<uint32_t>(sizeof(settings)),
        distance, mode, rounding, outline, red, green, blue, (flags & 1) != 0, (flags & 16) != 0, (flags & 32) != 0,
        (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0, (flags & 64) != 0, (flags & 128) != 0, (flags & 256) != 0};
    return client.player_screen_overlay_v2 ? client.player_screen_overlay_v2(flags == -1 ? nullptr : &settings)
                                           : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPositionTrail(
    JNIEnv*, jclass, jint mode, jint key, jint event_limit, jint effect, jboolean show, jboolean blue,
    jboolean exclude_listed) {
    const OpenDripJvmPositionTrailV1 settings{sizeof(settings), static_cast<uint32_t>(key), mode, event_limit,
                                              effect, 1, show, exclude_listed, 0, 1.0f, 0.0f, blue ? 1.0f : 0.0f};
    return client.position_trail ? client.position_trail(mode == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPositionTrailPolicy(JNIEnv*, jclass, jint flags,
                                                                     jint delay_millis) {
    const OpenDripJvmPositionTrailPolicyV1 settings{
        flags == -2 ? 0u : static_cast<uint32_t>(sizeof(settings)), delay_millis,
        (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, (flags & 8) != 0, (flags & 16) != 0,
    };
    return client.position_trail_policy ? client.position_trail_policy(flags == -1 ? nullptr : &settings)
                                        : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setPositionTrailTestActive(JNIEnv*, jclass, jboolean active) {
    return client.test_position_trail_active ? client.test_position_trail_active(active ? 1 : 0)
                                             : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_testBlockInReasonOne(JNIEnv*, jclass) {
    return client.test_block_in_reason_one ? client.test_block_in_reason_one() : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setBacktrack(
    JNIEnv*, jclass, jint flags, jint hold_millis, jfloat minimum, jfloat maximum) {
    const OpenDripJvmBacktrackV1 settings{flags == -2 ? 0u : static_cast<uint32_t>(sizeof(settings)),
        hold_millis, minimum, maximum, (flags & 1) != 0, 0, 0, 0, 0, 0, 0};
    return client.set_backtrack ? client.set_backtrack(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setLagRange(JNIEnv*, jclass, jint flags, jint delay_millis) {
    const OpenDripJvmLagRangeV1 settings{flags == -2 ? 0u : static_cast<uint32_t>(sizeof(settings)),
        delay_millis, (flags & 1) != 0, 0, 0, 0, 0, 0};
    return client.set_lag_range ? client.set_lag_range(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_queryNativeDelays(JNIEnv* env, jclass, jboolean invalid_output) {
    uint8_t held = 0xff;
    int32_t mode = -1;
    int32_t delay = -1;
    const int read_status = client.query_native_read
        ? client.query_native_read(0, invalid_output ? nullptr : &held) : OPENDRIP_NOT_STARTED;
    const int write_status = client.query_native_write
        ? client.query_native_write(&mode, invalid_output ? nullptr : &delay) : OPENDRIP_NOT_STARTED;
    const std::array<jint, 5> values{read_status, held, write_status, mode, delay};
    const auto count = static_cast<jsize>(values.size());
    const auto result = env->NewIntArray(count);
    if (result) {
        env->SetIntArrayRegion(result, 0, count, values.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setNioDelay(JNIEnv*, jclass, jint mode, jint millis) {
    return client.set_test_write_delay ? client.set_test_write_delay(mode, millis) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_supportsCompute(JNIEnv*, jclass) {
    GLint major = 0;
    GLint minor = 0;
    glGetIntegerv(0x821b, &major); // GL_MAJOR_VERSION
    glGetIntegerv(0x821c, &minor); // GL_MINOR_VERSION
    return major > 4 || (major == 4 && minor >= 3) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL Java_Fixture_graphicsVersion(JNIEnv* env, jclass) {
    const auto* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    return version ? env->NewStringUTF(version) : nullptr;
}

constexpr GLenum compute_shader_invocations = 0x82f5;
constexpr GLenum primitives_generated = 0x8c87;
constexpr GLenum samples_passed = 0x8914;

static jint begin_query(GLenum target) {
    using GenQueries = void(APIENTRY*)(GLsizei, GLuint*);
    using BeginQuery = void(APIENTRY*)(GLenum, GLuint);
    const auto generate = reinterpret_cast<GenQueries>(reinterpret_cast<void*>(wglGetProcAddress("glGenQueries")));
    const auto begin = reinterpret_cast<BeginQuery>(reinterpret_cast<void*>(wglGetProcAddress("glBeginQuery")));
    GLuint query = 0;
    generate(1, &query);
    if (query) {
        begin(target, query);
    }
    return static_cast<jint>(query);
}

static jint end_query(GLenum target, jint name) {
    if (!name) {
        return -1;
    }
    using EndQuery = void(APIENTRY*)(GLenum);
    using GetQuery = void(APIENTRY*)(GLuint, GLenum, GLuint*);
    using DeleteQueries = void(APIENTRY*)(GLsizei, const GLuint*);
    const auto end = reinterpret_cast<EndQuery>(reinterpret_cast<void*>(wglGetProcAddress("glEndQuery")));
    const auto get = reinterpret_cast<GetQuery>(reinterpret_cast<void*>(wglGetProcAddress("glGetQueryObjectuiv")));
    const auto destroy = reinterpret_cast<DeleteQueries>(reinterpret_cast<void*>(wglGetProcAddress("glDeleteQueries")));
    const auto query = static_cast<GLuint>(name);
    GLuint count = 0;
    end(target);
    get(query, 0x8866, &count); // GL_QUERY_RESULT
    destroy(1, &query);
    return static_cast<jint>(count);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_beginWorldComputeQuery(JNIEnv*, jclass) {
    GLint major = 0, minor = 0;
    glGetIntegerv(0x821b, &major);
    glGetIntegerv(0x821c, &minor);
    if ((major < 4 || (major == 4 && minor < 6)) && !has_gl_extension("GL_ARB_pipeline_statistics_query")) {
        return 0;
    }
    return begin_query(compute_shader_invocations);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_endWorldComputeQuery(JNIEnv*, jclass, jint name) {
    return end_query(compute_shader_invocations, name);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_beginPrimitiveQuery(JNIEnv*, jclass) {
    return begin_query(primitives_generated);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_endPrimitiveQuery(JNIEnv*, jclass, jint name) {
    return end_query(primitives_generated, name);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_hudAlphaSamples(JNIEnv*, jclass, jint query, jint exit_mode) {
    constexpr GLfloat rejected_reference = 0.375f;
    enum class Exit { inherited, hud_glyphs, world_players };
    struct AlphaState {
        GLboolean enabled;
        GLint comparison;
        GLfloat reference;
    };
    static AlphaState saved{};
    AlphaState state{glIsEnabled(GL_ALPHA_TEST), 0, 0.f};
    glGetIntegerv(GL_ALPHA_TEST_FUNC, &state.comparison);
    glGetFloatv(GL_ALPHA_TEST_REF, &state.reference);
    if (!query) {
        saved = state;
        glAlphaFunc(GL_NEVER, rejected_reference);
        glEnable(GL_ALPHA_TEST);
        query = begin_query(samples_passed);
        if (query) {
            return query;
        }
    }
    const auto count = end_query(samples_passed, query);
    glAlphaFunc(static_cast<GLenum>(saved.comparison), saved.reference);
    (saved.enabled ? glEnable : glDisable)(GL_ALPHA_TEST);
    const auto exit = static_cast<Exit>(exit_mode);
    const bool expected_alpha = exit == Exit::inherited
        ? state.comparison == GL_NEVER && state.reference == rejected_reference
        : (state.comparison == GL_GREATER || (exit == Exit::world_players && state.comparison == GL_GEQUAL)) &&
          state.reference == 0.1f;
    return state.enabled && expected_alpha &&
           glGetError() == GL_NO_ERROR ? count : -1;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_hudGlyphSamples(JNIEnv*, jclass, jint query, jboolean clip) {
    if (!query) {
        if (clip) {
            frame_scissor[2] = 0;
            glScissor(frame_scissor[0], frame_scissor[1], frame_scissor[2], frame_scissor[3]);
            if (graphics_mode == GraphicsMode::panel_history_scissor) {
                panel_history_scissor_probe.seed();
            }
        }
        return begin_query(samples_passed);
    }
    const auto count = end_query(samples_passed, query);
    return glGetError() == GL_NO_ERROR ? count : -1;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_worldGlyphDepthSamples(JNIEnv*, jclass, jint query) {
    if (!query) {
        const auto started = begin_query(samples_passed);
        if (started > 0) {
            glDepthFunc(GL_LESS);
        }
        return started;
    }
    const auto count = end_query(samples_passed, query);
    GLint function = GL_ALWAYS;
    GLboolean writes = GL_FALSE;
    glGetIntegerv(GL_DEPTH_FUNC, &function);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &writes);
    glDepthFunc(GL_LEQUAL);
    return function == GL_LESS && glIsEnabled(GL_DEPTH_TEST) &&
           writes == (dropped_item_depth_write ? GL_TRUE : GL_FALSE) && glGetError() == GL_NO_ERROR ? count : -1;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_worldGlyphTextureProbe(JNIEnv*, jclass, jboolean begin,
                                                                           jint exit) {
    enum class ScratchTextureExit { cleared, either };
    using ActiveTexture = void(APIENTRY*)(GLenum);
    using GenSamplers = void(APIENTRY*)(GLsizei, GLuint*);
    using BindSampler = void(APIENTRY*)(GLuint, GLuint);
    using SamplerParameteri = void(APIENTRY*)(GLuint, GLenum, GLint);
    using DeleteSamplers = void(APIENTRY*)(GLsizei, const GLuint*);
    const auto activate = reinterpret_cast<ActiveTexture>(reinterpret_cast<void*>(wglGetProcAddress("glActiveTexture")));
    const auto generate = reinterpret_cast<GenSamplers>(reinterpret_cast<void*>(wglGetProcAddress("glGenSamplers")));
    const auto bind = reinterpret_cast<BindSampler>(reinterpret_cast<void*>(wglGetProcAddress("glBindSampler")));
    const auto parameter = reinterpret_cast<SamplerParameteri>(
        reinterpret_cast<void*>(wglGetProcAddress("glSamplerParameteri")));
    const auto destroy = reinterpret_cast<DeleteSamplers>(reinterpret_cast<void*>(wglGetProcAddress("glDeleteSamplers")));
    if (!activate || !generate || !bind || !parameter || !destroy) {
        return JNI_FALSE;
    }
    constexpr GLenum texture0 = 0x84c0, active_texture = 0x84e0, sampler_binding = 0x8919;
    constexpr GLenum probe_active = texture0 + 3;
    static struct Bindings {
        std::array<GLuint, 2> textures{}, samplers{};
        GLint active = 0;
        std::array<GLint, 2> previous_textures{}, previous_samplers{};
    } before;
    GLint active = 0;
    glGetIntegerv(active_texture, &active);
    if (begin) {
        before.active = active;
        glGenTextures(static_cast<GLsizei>(before.textures.size()), before.textures.data());
        generate(static_cast<GLsizei>(before.samplers.size()), before.samplers.data());
        // Window HUD composition inherits unit 4, so the binding probe must allow base-level-only textures.
        for (const GLuint sampler : before.samplers) {
            parameter(sampler, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            parameter(sampler, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        }
    }
    const auto expected_exit = static_cast<ScratchTextureExit>(exit);
    const bool cleared = expected_exit == ScratchTextureExit::cleared ||
                         (expected_exit == ScratchTextureExit::either && active == static_cast<GLint>(texture0));
    bool matched = begin || active == static_cast<GLint>(cleared ? texture0 : probe_active);
    for (std::size_t index = 0; index < before.textures.size(); ++index) {
        const auto slot = 4 + static_cast<GLuint>(index);
        activate(texture0 + slot);
        matched = matched && before.textures[index] && before.samplers[index];
        GLint texture = 0, sampler = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        glGetIntegerv(sampler_binding, &sampler);
        if (begin) {
            before.previous_textures[index] = texture;
            before.previous_samplers[index] = sampler;
            glBindTexture(GL_TEXTURE_2D, before.textures[index]);
            bind(slot, before.samplers[index]);
        } else {
            const auto expected_texture = cleared ? 0 : static_cast<GLint>(before.textures[index]);
            matched = matched && texture == expected_texture &&
                      sampler == static_cast<GLint>(before.samplers[index]);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(before.previous_textures[index]));
            bind(slot, static_cast<GLuint>(before.previous_samplers[index]));
        }
    }
    if (begin) {
        activate(probe_active);
    } else {
        activate(static_cast<GLenum>(before.active));
        glDeleteTextures(static_cast<GLsizei>(before.textures.size()), before.textures.data());
        destroy(static_cast<GLsizei>(before.samplers.size()), before.samplers.data());
        before = {};
    }
    return matched && glGetError() == GL_NO_ERROR ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_hudGlyphStorageProbe(JNIEnv*, jclass, jboolean begin) {
    struct Gl {
#define LOAD_GL(name, ...) \
        using name##Function = void (APIENTRY*)(__VA_ARGS__); \
        name##Function name = reinterpret_cast<name##Function>(reinterpret_cast<void*>(wglGetProcAddress("gl" #name)));
        LOAD_GL(GenBuffers, GLsizei, GLuint*)
        LOAD_GL(DeleteBuffers, GLsizei, const GLuint*)
        LOAD_GL(BindBuffer, GLenum, GLuint)
        LOAD_GL(BufferData, GLenum, std::ptrdiff_t, const void*, GLenum)
        LOAD_GL(BindBufferRange, GLenum, GLuint, GLuint, std::ptrdiff_t, std::ptrdiff_t)
        LOAD_GL(GetIntegeri_v, GLenum, GLuint, GLint*)
        LOAD_GL(GetInteger64i_v, GLenum, GLuint, std::int64_t*)
#undef LOAD_GL
    } gl;
    constexpr GLenum storage = 0x90d2, binding = 0x90d3, range_start = 0x90d4, range_size = 0x90d5;
    constexpr GLenum offset_alignment = 0x90df, static_draw = 0x88e4;
    constexpr GLuint slots = 3;
    static std::array<GLuint, 2> buffers;
    static GLint previous_generic = 0;
    GLint alignment = 0;
    glGetIntegerv(offset_alignment, &alignment);
    const auto offset = [alignment](GLuint slot) { return std::ptrdiff_t{alignment} * (slot + 1); };
    const auto size = [](GLuint slot) { return std::ptrdiff_t{16} * (slot + 1); };

    if (begin) {
        // The fixture owns this context and starts with unbound indexed slots.
        for (GLuint slot = 0; slot < slots; ++slot) {
            GLint buffer = 0;
            gl.GetIntegeri_v(binding, slot, &buffer);
            if (buffer != 0) {
                return JNI_FALSE;
            }
        }
        glGetIntegerv(binding, &previous_generic);
        gl.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
        gl.BindBuffer(storage, buffers[0]);
        gl.BufferData(storage, offset(slots - 1) + size(slots - 1), nullptr, static_draw);
        for (GLuint slot = 0; slot < slots; ++slot) {
            gl.BindBufferRange(storage, slot, buffers[0], offset(slot), size(slot));
        }
        gl.BindBuffer(storage, buffers[1]);
        return buffers[0] && buffers[1] && glGetError() == GL_NO_ERROR ? JNI_TRUE : JNI_FALSE;
    }

    GLint generic = 0;
    glGetIntegerv(binding, &generic);
    bool matched = generic == static_cast<GLint>(buffers[1]);
    for (GLuint slot = 0; slot < slots; ++slot) {
        GLint buffer = 0;
        std::int64_t start = 0, length = 0;
        gl.GetIntegeri_v(binding, slot, &buffer);
        gl.GetInteger64i_v(range_start, slot, &start);
        gl.GetInteger64i_v(range_size, slot, &length);
        matched = matched && buffer == static_cast<GLint>(buffers[0]) && start == offset(slot) && length == size(slot);
    }
    gl.DeleteBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
    gl.BindBuffer(storage, static_cast<GLuint>(previous_generic));
    return matched && glGetError() == GL_NO_ERROR ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jfloat JNICALL Java_Fixture_getReachRange(JNIEnv*, jclass) {
    float range = -1.0f;
    if (client.get_reach_range) {
        client.get_reach_range(&range);
    }
    return range;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_viewKey(JNIEnv*, jclass, jboolean down) {
    static bool injected = false;
    if (!down && !injected) {
        return JNI_TRUE;
    }
    if (down && (!surface || GetForegroundWindow() != surface->window() || GetAsyncKeyState(VK_F24) < 0)) {
        return JNI_FALSE;
    }
    INPUT key{};
    key.type = INPUT_KEYBOARD;
    key.ki.wVk = VK_F24;
    key.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    if (SendInput(1, &key, sizeof(key)) != 1) {
        return JNI_FALSE;
    }
    injected = down != JNI_FALSE;
    return JNI_TRUE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_viewMotion(JNIEnv*, jclass, jint x, jint y) {
    RECT bounds{};
    if (!surface || GetForegroundWindow() != surface->window() || !GetClientRect(surface->window(), &bounds)) {
        return JNI_FALSE;
    }
    SendMessageW(surface->window(), WM_MOUSEMOVE, 0, MAKELPARAM(x + bounds.right / 2, y + bounds.bottom / 2));
    return JNI_TRUE;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_associatedCyanPixels(JNIEnv*, jclass) {
    return associated_cyan_pixels;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_associatedBottom(JNIEnv*, jclass) {
    return associated_bottom;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_focusTrajectoryWindow(JNIEnv*, jclass) {
    if (!surface || graphics_mode != GraphicsMode::trajectory) {
        return JNI_FALSE;
    }
    const HWND window = surface->window();
    SetWindowTextW(window, L"OpenDrip WGL fixture");
    return force_fixture_foreground(window) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_trajectoryForeground(JNIEnv*, jclass) {
    const bool current = surface && GetForegroundWindow() == surface->window();
    return (current ? 1 : 0) | (trajectory_swap_foreground ? 2 : 0);
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_trajectoryPixels(JNIEnv* env, jclass) {
    const auto length = static_cast<jsize>(trajectory_pixels.size());
    const auto result = env->NewIntArray(length);
    if (result) {
        env->SetIntArrayRegion(result, 0, length, trajectory_pixels.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_playerTagPixels(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(player_tag_pixels.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, player_tag_pixels.data());
    }
    return result;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_immediateTagDrawState(
    JNIEnv*, jclass, jboolean seed, jint face, jint winding, jint rgb_equation, jint alpha_equation) {
    if (seed) {
        using BlendEquationSeparate = void(APIENTRY*)(GLenum, GLenum);
        const auto set_equations = reinterpret_cast<BlendEquationSeparate>(
            reinterpret_cast<void*>(wglGetProcAddress("glBlendEquationSeparate")));
        if (!set_equations) {
            return JNI_FALSE;
        }
        glCullFace(static_cast<GLenum>(face));
        glFrontFace(static_cast<GLenum>(winding));
        set_equations(static_cast<GLenum>(rgb_equation), static_cast<GLenum>(alpha_equation));
    }
    constexpr GLenum blend_equation_rgb = 0x8009;
    constexpr GLenum blend_equation_alpha = 0x883d;
    std::array<GLint, 4> state{};
    glGetIntegerv(GL_CULL_FACE_MODE, &state[0]);
    glGetIntegerv(GL_FRONT_FACE, &state[1]);
    glGetIntegerv(blend_equation_rgb, &state[2]);
    glGetIntegerv(blend_equation_alpha, &state[3]);
    return glGetError() == GL_NO_ERROR && state == std::array{face, winding, rgb_equation, alpha_equation};
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_playerTagHostState(JNIEnv* env, jclass) {
    constexpr std::array<GLenum, 6> properties{GL_CULL_FACE_MODE, GL_FRONT_FACE, 0x80c9, 0x80c8, 0x8009, 0x883d};
    std::array<jint, 11> state{};
    for (std::size_t i = 0; i < properties.size(); ++i) {
        glGetIntegerv(properties[i], &state[i]);
    }
    state[6] = glIsEnabled(GL_CULL_FACE);
    state[7] = glIsEnabled(GL_BLEND);
    state[8] = glIsEnabled(GL_ALPHA_TEST);
    state[9] = glIsEnabled(GL_DEPTH_TEST);
    GLboolean depth_write = GL_FALSE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
    state[10] = depth_write;
    const auto size = static_cast<jsize>(state.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, state.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_exchangeWorldDepthFlags(JNIEnv*, jclass, jint flags) {
    GLboolean depth_write = GL_FALSE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
    const jint previous = (glIsEnabled(GL_DEPTH_TEST) ? 1 : 0) | (depth_write ? 2 : 0);
    if (flags >= 0) {
        if (flags & 1) {
            glEnable(GL_DEPTH_TEST);
        } else {
            glDisable(GL_DEPTH_TEST);
        }
        glDepthMask((flags & 2) ? GL_TRUE : GL_FALSE);
    }
    return previous;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_exchangeWorldRasterState(
    JNIEnv* env, jclass, jint test, jint function, jint write, jint cull) {
    GLint previous_function = 0;
    GLboolean previous_write = GL_FALSE;
    glGetIntegerv(GL_DEPTH_FUNC, &previous_function);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &previous_write);
    const std::array<jint, 4> previous{glIsEnabled(GL_DEPTH_TEST), previous_function, previous_write,
                                      glIsEnabled(GL_CULL_FACE)};
    if (test >= 0) {
        (test ? glEnable : glDisable)(GL_DEPTH_TEST);
        glDepthFunc(static_cast<GLenum>(function));
        glDepthMask(write ? GL_TRUE : GL_FALSE);
        (cull ? glEnable : glDisable)(GL_CULL_FACE);
    }
    const auto length = static_cast<jsize>(previous.size());
    const auto result = env->NewIntArray(length);
    if (result) {
        env->SetIntArrayRegion(result, 0, length, previous.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_exchangeWorldBlendState(
    JNIEnv* env, jclass, jint enabled, jint src_rgb, jint dst_rgb, jint src_alpha, jint dst_alpha) {
    const auto previous = read_fixture_blend();
    if (enabled >= 0) {
        using BlendFuncSeparate = void (APIENTRY*)(GLenum, GLenum, GLenum, GLenum);
        const auto set_factors = reinterpret_cast<BlendFuncSeparate>(
            reinterpret_cast<void*>(wglGetProcAddress("glBlendFuncSeparate")));
        if (!set_factors) {
            return nullptr;
        }
        (enabled ? glEnable : glDisable)(GL_BLEND);
        set_factors(src_rgb, dst_rgb, src_alpha, dst_alpha);
    }
    const auto length = static_cast<jsize>(previous.size());
    const auto result = env->NewIntArray(length);
    if (result) {
        env->SetIntArrayRegion(result, 0, length, previous.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_exchangeHudAlphaState(
    JNIEnv* env, jclass, jint enabled, jint function, jint reference_bits) {
    static_assert(sizeof(jint) == sizeof(GLfloat));
    GLint previous_function = 0;
    GLfloat previous_reference = 0.0f;
    glGetIntegerv(GL_ALPHA_TEST_FUNC, &previous_function);
    glGetFloatv(GL_ALPHA_TEST_REF, &previous_reference);
    jint previous_reference_bits = 0;
    std::memcpy(&previous_reference_bits, &previous_reference, sizeof(previous_reference_bits));
    const std::array<jint, 3> previous{glIsEnabled(GL_ALPHA_TEST), previous_function, previous_reference_bits};
    if (enabled >= 0) {
        GLfloat reference = 0.0f;
        std::memcpy(&reference, &reference_bits, sizeof(reference));
        (enabled ? glEnable : glDisable)(GL_ALPHA_TEST);
        glAlphaFunc(static_cast<GLenum>(function), reference);
    }
    const auto length = static_cast<jsize>(previous.size());
    const auto result = env->NewIntArray(length);
    if (result) {
        env->SetIntArrayRegion(result, 0, length, previous.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_exchangeLegacyWorldLighting(JNIEnv*, jclass, jint requested) {
    const auto previous = glIsEnabled(GL_LIGHTING);
    if (requested >= 0) {
        (requested ? glEnable : glDisable)(GL_LIGHTING);
    }
    return previous;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_beginWorldTextureProbe(JNIEnv* env, jclass, jboolean legacy) {
    using Probe = WorldTextureProbe;
    const auto select = reinterpret_cast<Probe::Select>(reinterpret_cast<void*>(wglGetProcAddress("glActiveTexture")));
    if (!select || world_texture_probe) {
        return nullptr;
    }
    Probe probe{select, legacy == JNI_TRUE};
    probe.host = probe.capture();
    glGenTextures(static_cast<GLsizei>(probe.textures.size()), probe.textures.data());
    if (std::find(probe.textures.begin(), probe.textures.end(), 0) != probe.textures.end()) {
        probe.finish();
        return nullptr;
    }

    Probe::State seeded{7};
    constexpr std::array bits{0, 1, 1, 0, 0, 1, 1, 1};
    for (int unit = 0; unit < Probe::units; ++unit) {
        seeded[1 + unit] = static_cast<jint>(probe.textures[unit]);
        seeded[1 + Probe::units + unit] = probe.legacy ? bits[unit] : -1;
    }
    probe.apply(seeded);
    std::array<jint, 1 + 2 * Probe::units + 4> values{};
    const auto live = probe.capture();
    std::copy(live.begin(), live.end(), values.begin());
    for (int unit = 0; unit < 4; ++unit) {
        values[live.size() + unit] = static_cast<jint>(probe.textures[Probe::units + unit]);
    }
    const auto length = static_cast<jsize>(values.size());
    const auto result = env->NewIntArray(length);
    if (!result) {
        probe.finish();
        return nullptr;
    }
    env->SetIntArrayRegion(result, 0, length, values.data());
    world_texture_probe.emplace(probe);
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_readWorldTextureProbe(JNIEnv* env, jclass) {
    if (!world_texture_probe) {
        return nullptr;
    }
    const auto values = world_texture_probe->capture();
    const auto length = static_cast<jsize>(values.size());
    const auto result = env->NewIntArray(length);
    if (result) {
        env->SetIntArrayRegion(result, 0, length, values.data());
    }
    return result;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_endWorldTextureProbe(JNIEnv*, jclass) {
    if (world_texture_probe) {
        world_texture_probe->finish();
        world_texture_probe.reset();
    }
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_captureSwapBlend(JNIEnv*, jclass, jboolean inspect_world_equipment) {
    if (next_hud_viewport || may_draw_panel_scissor() || graphics_mode == GraphicsMode::radar ||
        graphics_mode == GraphicsMode::fireball_warning ||
        graphics_mode == GraphicsMode::bed_labels || graphics_mode == GraphicsMode::dropped_items ||
        graphics_mode == GraphicsMode::trajectory) {
        swap_blend = read_fixture_blend();
        swap_raster.depth_test = glIsEnabled(GL_DEPTH_TEST);
        glGetIntegerv(GL_DEPTH_FUNC, &swap_raster.depth_function);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &swap_raster.depth_write);
        swap_raster.cull = glIsEnabled(GL_CULL_FACE);
        if (inspect_world_equipment) {
            ScreenEquipmentPixels pixels{};
            glReadPixels(0, 0, width, warning_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            world_equipment_before_swap.fill(0);
            for (std::size_t i = 0; i < pixels.size(); i += 4) {
                const auto [red, green, blue] = std::array{pixels[i], pixels[i + 1], pixels[i + 2]};
                world_equipment_before_swap[0] += red > 240 && red == green && red == blue;
                const auto rgb = (red << 16) | (green << 8) | blue;
                const auto tint = std::find(equipment_rgb.begin(), equipment_rgb.end(), rgb);
                if (tint != equipment_rgb.end()) {
                    ++world_equipment_before_swap[1 + (tint - equipment_rgb.begin())];
                }
                world_equipment_before_swap.back() += blue > 200 && red < 100 && green < 50;
            }
        }
        const auto select = reinterpret_cast<WorldTextureProbe::Select>(
            reinterpret_cast<void*>(wglGetProcAddress("glActiveTexture")));
        if (select) {
            GLint active = 0;
            glGetIntegerv(WorldTextureProbe::active_texture, &active);
            swap_texture_selection = SwapTextureSelection{select, static_cast<GLenum>(active)};
            // A completed window frame selects zero, and a small frame leaves four selected.
            select(WorldTextureProbe::texture0 + 3);
        }
    }
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_worldEquipmentBeforeSwap(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(world_equipment_before_swap.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, world_equipment_before_swap.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_equipmentWhitePixels(JNIEnv*, jclass) {
    return equipment_white_pixels;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_equipmentChainPixels(JNIEnv*, jclass) {
    return equipment_chain_pixels;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_equipmentColorPixels(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(equipment_color_pixels.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, equipment_color_pixels.data());
    }
    return result;
}

namespace {

bool screen_equipment_green(const GLubyte* pixel) {
    return pixel[1] > pixel[0] + 25 && pixel[1] > pixel[2] + 75;
}

bool screen_equipment_red(const GLubyte* pixel) {
    return pixel[0] > 120 && pixel[0] > pixel[1] + 60 && std::abs(pixel[1] - pixel[2]) < 5;
}

bool screen_equipment_changed(const GLubyte* pixel) {
    const GLubyte clear = gray_screen_background ? screen_overlay_gray : 0;
    return pixel[0] != clear || pixel[1] != clear || pixel[2] != clear;
}

int screen_health_band(const GLubyte* pixel) {
    const auto [red, green, blue] = std::array{pixel[0], pixel[1], pixel[2]};
    if (blue > 12) return -1;
    if (red == 0 && green == 0 && blue == 0) return 0;
    if (red >= 240 && green >= 175 && green <= 205) return 3;
    if (red > 120 && red > green * 2) return 1;
    if (green > 120 && green > red * 2) return 2;
    return -1;
}

}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_captureScreenEquipmentBeforeSwap(JNIEnv*, jclass, jboolean compare_always) {
    capture_screen_equipment = true;
    // The layout probe needs writable HUD depth clears, with depth testing still enabled.
    glDepthMask(GL_TRUE);
    if (compare_always) {
        expected_trajectory_depth_function = GL_ALWAYS;
        glDepthFunc(GL_ALWAYS);
    }
    ScreenEquipmentPixels pixels{};
    glReadPixels(0, 0, width, warning_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    if (glGetError() != GL_NO_ERROR) {
        return -1;
    }
    jint count = 0;
    for (std::size_t index = 0; index < pixels.size(); index += 4) {
        count += screen_equipment_changed(&pixels[index]);
    }
    return count;
}

static jboolean probe_blend_equations(jboolean seed, const std::array<GLint, 2>& expected) {
    using BlendEquationSeparate = void(APIENTRY*)(GLenum, GLenum);
    const auto set = reinterpret_cast<BlendEquationSeparate>(
        reinterpret_cast<void*>(wglGetProcAddress("glBlendEquationSeparate")));
    if (!set) {
        return JNI_FALSE;
    }
    static std::array<GLint, 2> saved{};
    std::array<GLint, 2> state{};
    glGetIntegerv(0x8009, &state[0]); // GL_BLEND_EQUATION_RGB
    glGetIntegerv(0x883d, &state[1]); // GL_BLEND_EQUATION_ALPHA
    if (seed) {
        saved = state;
        set(expected[0], expected[1]);
        return glGetError() == GL_NO_ERROR;
    }
    set(saved[0], saved[1]);
    return state == expected && glGetError() == GL_NO_ERROR;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_screenBlendEquations(JNIEnv*, jclass, jboolean seed) {
    return probe_blend_equations(seed, {0x8008, 0x800b}); // GL_MAX and GL_FUNC_REVERSE_SUBTRACT
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_hudAlphaReverseBlendEquations(JNIEnv*, jclass, jboolean seed) {
    return probe_blend_equations(seed, {0x8006, 0x800b}); // GL_FUNC_ADD and GL_FUNC_REVERSE_SUBTRACT
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_warningBlendEquations(JNIEnv*, jclass, jboolean seed) {
    return probe_blend_equations(seed, {0x800b, 0x800b}); // GL_FUNC_REVERSE_SUBTRACT
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_hudAlphaMaxBlendEquations(JNIEnv*, jclass, jboolean seed) {
    return probe_blend_equations(seed, {0x8006, 0x8008}); // GL_FUNC_ADD and GL_MAX
}

static void fixture_capture_hud_layer() {
    using AttachmentParameter = void (APIENTRY*)(GLenum, GLenum, GLenum, GLint*);
    const auto attachment_parameter = reinterpret_cast<AttachmentParameter>(
        reinterpret_cast<void*>(wglGetProcAddress("glGetFramebufferAttachmentParameteriv")));
    constexpr GLenum draw_framebuffer = 0x8ca9;
    constexpr GLenum draw_framebuffer_binding = 0x8ca6;
    constexpr GLenum color_attachment = 0x8ce0;
    constexpr GLenum object_name = 0x8cd1;
    glGetIntegerv(draw_framebuffer_binding, &hud_scene_layer[0]);
    if (hud_scene_layer[0] && attachment_parameter) {
        // The client's framebuffer availability callback runs with the scene-effect layer bound.
        attachment_parameter(draw_framebuffer, color_attachment, object_name, &hud_scene_layer[1]);
        if (hud_scene_layer[1]) {
            GLint previous_texture = 0;
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_texture);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(hud_scene_layer[1]));
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &hud_scene_layer[2]);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &hud_scene_layer[3]);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previous_texture));
        }
    }
}

extern "C" JNIEXPORT void JNICALL Java_bqs_captureHudLayer(JNIEnv*, jclass) {
    fixture_capture_hud_layer();
}

// Alternate host-naming profiles map fixture class bqs to the readable
// net.minecraft.client.renderer.OpenGlHelper class; keep its native hook
// resolvable under the mapped JNI symbol name.
extern "C" JNIEXPORT void JNICALL
Java_net_minecraft_client_renderer_OpenGlHelper_captureHudLayer(JNIEnv*, jclass) {
    fixture_capture_hud_layer();
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_hudSceneLayer(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(hud_scene_layer.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, hud_scene_layer.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_sceneMaskedAlpha(JNIEnv* env, jclass) {
    const auto [framebuffer, texture, layer_width, layer_height] = hud_scene_layer;
    using BindFramebuffer = void(APIENTRY*)(GLenum, GLuint);
    const auto bind = reinterpret_cast<BindFramebuffer>(
        reinterpret_cast<void*>(wglGetProcAddress("glBindFramebuffer")));
    std::array<jint, 2> samples{-1, -1};
    if (bind && framebuffer > 0 && texture > 0 && layer_width > 0 && layer_height > 0) {
        const auto area = static_cast<std::size_t>(layer_width) * static_cast<std::size_t>(layer_height);
        std::vector<GLubyte> stencil(area);
        std::vector<GLubyte> rgba(area * 4);
        constexpr GLenum read_framebuffer = 0x8ca8;
        constexpr GLenum read_framebuffer_binding = 0x8caa;
        GLint previous = 0, read_buffer = GL_NONE, alignment = 0;
        glGetIntegerv(read_framebuffer_binding, &previous);
        glGetIntegerv(GL_PACK_ALIGNMENT, &alignment);
        bind(read_framebuffer, static_cast<GLuint>(framebuffer));
        glGetIntegerv(GL_READ_BUFFER, &read_buffer);
        glReadBuffer(0x8ce0); // GL_COLOR_ATTACHMENT0
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, layer_width, layer_height, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, stencil.data());
        glReadPixels(0, 0, layer_width, layer_height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        glPixelStorei(GL_PACK_ALIGNMENT, alignment);
        glReadBuffer(static_cast<GLenum>(read_buffer));
        bind(read_framebuffer, static_cast<GLuint>(previous));
        if (glGetError() == GL_NO_ERROR) {
            samples = {0, 255};
            for (std::size_t index = 0; index < area; ++index) {
                if (stencil[index] == 1) {
                    ++samples[0];
                    samples[1] = (std::min)(samples[1], static_cast<jint>(rgba[index * 4 + 3]));
                }
            }
        }
    }
    const auto result = env->NewIntArray(static_cast<jsize>(samples.size()));
    if (result) {
        env->SetIntArrayRegion(result, 0, static_cast<jsize>(samples.size()), samples.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_liveHudSceneLayerObjects(JNIEnv*, jclass,
                                                                       jint framebuffer, jint texture) {
    using IsFramebuffer = GLboolean (APIENTRY*)(GLuint);
    const auto is_framebuffer = reinterpret_cast<IsFramebuffer>(
        reinterpret_cast<void*>(wglGetProcAddress("glIsFramebuffer")));
    if (!is_framebuffer) {
        return -1;
    }
    return (is_framebuffer(static_cast<GLuint>(framebuffer)) == GL_TRUE) +
           (glIsTexture(static_cast<GLuint>(texture)) == GL_TRUE);
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_screenEquipmentPixels(JNIEnv* env, jclass) {
    // Total changed pixels, armor and sword horizontal bounds and counts, tools, annotations and bed caption.
    std::array<jint, 10> counts{0, 0, width, -1, 0, width, -1, 0, 0, 0};
    if (!screen_equipment_pixels) {
        counts.fill(-1);
    } else {
        const auto& pixels = *screen_equipment_pixels;
        for (std::size_t index = 0; index < pixels.size(); index += 4) {
            const auto* pixel = &pixels[index];
            const auto [red, green, blue] = std::array{pixel[0], pixel[1], pixel[2]};
            const auto x = static_cast<jint>(index / 4 % width);
            counts[0] += screen_equipment_changed(pixel);
            if (screen_equipment_green(pixel)) {
                ++counts[1];
                counts[2] = (std::min)(counts[2], x);
                counts[3] = (std::max)(counts[3], x);
            }
            if (green > red + 25 && blue > red + 25 && blue > green - 75) {
                ++counts[4];
                counts[5] = (std::min)(counts[5], x);
                counts[6] = (std::max)(counts[6], x);
            }
            counts[7] += red > green + 20 && green > blue + 12;
            counts[8] += red > 220 && red == green && red == blue;
            counts[9] += screen_equipment_red(pixel);
        }
    }
    const auto size = static_cast<jsize>(counts.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, counts.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_screenHealthPixels(JNIEnv* env, jclass) {
    // Count and top-left bounds for the black, red, green and gold bands.
    constexpr std::array<jint, 5> empty_band{0, width, warning_height, -1, -1};
    std::array<jint, 20> counts{};
    if (!screen_equipment_pixels || !gray_screen_background) {
        counts.fill(-1);
    } else {
        for (std::size_t index = 0; index < counts.size(); index += empty_band.size()) {
            std::copy(empty_band.begin(), empty_band.end(), counts.begin() + index);
        }
        const auto& pixels = *screen_equipment_pixels;
        for (std::size_t index = 0; index < pixels.size(); index += 4) {
            const int band = screen_health_band(&pixels[index]);
            if (band <= 0) {
                continue;
            }
            const auto x = static_cast<jint>(index / 4 % width);
            const auto y = warning_height - 1 - static_cast<jint>(index / (4 * width));
            auto* bounds = counts.data() + band * empty_band.size();
            ++bounds[0];
            bounds[1] = (std::min)(bounds[1], x);
            bounds[2] = (std::min)(bounds[2], y);
            bounds[3] = (std::max)(bounds[3], x);
            bounds[4] = (std::max)(bounds[4], y);
        }
        // The recovered equipment sprites contain a few pure-black outline pixels.
        // The health-bar backdrop is a large connected rectangle, so ignore small black islands.
        std::vector<GLubyte> visited(width * warning_height, 0);
        std::vector<int> stack;
        auto* black = counts.data();
        for (int sy = 0; sy < warning_height; ++sy) {
            for (int sx = 0; sx < width; ++sx) {
                const int start = sx + sy * width;
                if (visited[start]) {
                    continue;
                }
                const auto* first = &pixels[(sx + (warning_height - 1 - sy) * width) * 4];
                if (screen_health_band(first) != 0) {
                    continue;
                }
                stack.clear();
                stack.push_back(start);
                visited[start] = 1;
                std::size_t area = 0;
                int left = sx, right = sx, top = sy, bottom = sy;
                while (!stack.empty()) {
                    const int current = stack.back();
                    stack.pop_back();
                    ++area;
                    const int x = current % width;
                    const int y = current / width;
                    left = (std::min)(left, x);
                    right = (std::max)(right, x);
                    top = (std::min)(top, y);
                    bottom = (std::max)(bottom, y);
                    constexpr int dx[4]{1, -1, 0, 0};
                    constexpr int dy[4]{0, 0, 1, -1};
                    for (int d = 0; d < 4; ++d) {
                        const int nx = x + dx[d], ny = y + dy[d];
                        if (nx < 0 || nx >= width || ny < 0 || ny >= warning_height) {
                            continue;
                        }
                        const int next = nx + ny * width;
                        if (visited[next]) {
                            continue;
                        }
                        const auto* pixel = &pixels[(nx + (warning_height - 1 - ny) * width) * 4];
                        if (screen_health_band(pixel) == 0) {
                            visited[next] = 1;
                            stack.push_back(next);
                        }
                    }
                }
                if (area >= 48) {
                    black[0] += static_cast<jint>(area);
                    black[1] = (std::min)(black[1], left);
                    black[2] = (std::min)(black[2], top);
                    black[3] = (std::max)(black[3], right);
                    black[4] = (std::max)(black[4], bottom);
                }
            }
        }
    }
    const auto size = static_cast<jsize>(counts.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, counts.data());
    }
    return result;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_saveScreenEquipmentReference(JNIEnv*, jclass, jint slot) {
    if (!screen_equipment_pixels || slot < 0 || slot >= static_cast<jint>(screen_equipment_references.size())) {
        return JNI_FALSE;
    }
    screen_equipment_references[slot] = *screen_equipment_pixels;
    return JNI_TRUE;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_screenBoxPixels(JNIEnv* env, jclass, jint sample_x, jint sample_y) {
    // Count, top-left bounds, dark gray outline pixels, blue pixels, and a sample in RGB order.
    std::array<jint, 10> counts{0, width, warning_height, -1, -1, 0, 0, -1, -1, -1};
    if (!screen_equipment_pixels || !gray_screen_background) {
        counts.fill(-1);
    } else {
        const auto& pixels = *screen_equipment_pixels;
        for (std::size_t index = 0; index < pixels.size(); index += 4) {
            const auto* pixel = &pixels[index];
            if (!screen_equipment_changed(pixel)) {
                continue;
            }
            const auto x = static_cast<jint>(index / 4 % width);
            const auto y = warning_height - 1 - static_cast<jint>(index / (4 * width));
            ++counts[0];
            counts[1] = (std::min)(counts[1], x);
            counts[2] = (std::min)(counts[2], y);
            counts[3] = (std::max)(counts[3], x);
            counts[4] = (std::max)(counts[4], y);
            counts[5] += pixel[0] < screen_overlay_gray && pixel[0] == pixel[1] && pixel[0] == pixel[2];
            counts[6] += pixel[2] > pixel[0] + 20 && pixel[2] > pixel[1] + 20;
        }
        if (sample_x == -1 && sample_y == -1 && counts[0] > 0) {
            sample_x = (counts[1] + counts[3]) / 2;
            sample_y = (counts[2] + counts[4]) / 2;
        }
        if (sample_x >= 0 && sample_x < width && sample_y >= 0 && sample_y < warning_height) {
            const auto offset = 4 * ((warning_height - 1 - sample_y) * width + sample_x);
            std::copy_n(pixels.data() + offset, 3, counts.begin() + 7);
        }
    }
    const auto size = static_cast<jsize>(counts.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, counts.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_screenEquipmentBedOverlap(JNIEnv* env, jclass) {
    std::array<jint, 4> counts{};
    if (!screen_equipment_pixels) {
        counts.fill(-1);
    } else {
        const auto& [equipment, bed] = screen_equipment_references;
        const auto& both = *screen_equipment_pixels;
        for (std::size_t index = 0; index < both.size(); index += 4) {
            if (!screen_equipment_green(&equipment[index])) {
                continue;
            }
            const auto* background = &bed[index];
            const auto* pixel = &both[index];
            if (background[0] >= 15 && background[0] == background[1] && background[0] == background[2]) {
                ++counts[0];
                counts[1] += screen_equipment_green(pixel) && pixel[1] >= equipment[index + 1] - 5;
            }
            if (screen_equipment_red(background)) {
                ++counts[2];
                counts[3] += screen_equipment_red(pixel);
            }
        }
    }
    const auto size = static_cast<jsize>(counts.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, counts.data());
    }
    return result;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_seedTrajectoryCullAll(JNIEnv*, jclass) {
    glGetIntegerv(GL_CULL_FACE_MODE, &trajectory_cull_face.emplace());
    glCullFace(GL_FRONT_AND_BACK);
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_seedPolygonOffset(JNIEnv*, jclass, jboolean strict_depth) {
    trajectory_offset = read_trajectory_offset();
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(trajectory_offset_factor, trajectory_offset_units);
    if (strict_depth) {
        glDepthFunc(GL_LESS);
    }
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_seedTrajectoryDepth(JNIEnv*, jclass) {
    inspect_trajectory_depth = true;
    glDepthMask(GL_TRUE);
    glClearDepth(0);
    glClear(GL_DEPTH_BUFFER_BIT);
    glClearDepth(1);
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_seedTrajectoryDepthNever(JNIEnv*, jclass) {
    expected_trajectory_depth_function = GL_NEVER;
    glDepthFunc(GL_NEVER);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_trajectoryDepthPixels(JNIEnv*, jclass) {
    return trajectory_depth_pixels;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_fireballWarningPixels(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(warning_pixels.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, warning_pixels.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_bedLabelPixels(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(bed_label_pixels.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, bed_label_pixels.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_bedPixel(JNIEnv*, jclass, jint x, jint y) {
    std::array<GLubyte, 4> rgba{};
    glReadPixels(x, warning_height - y - 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    if (glGetError() != GL_NO_ERROR) {
        return -1;
    }
    return (rgba[0] << 16) | (rgba[1] << 8) | rgba[2];
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_clipBedFrame(JNIEnv*, jclass, jboolean narrow) {
    glScissor(frame_scissor[0], frame_scissor[1], narrow ? 64 : frame_scissor[2], frame_scissor[3]);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setWarningList(JNIEnv*, jclass, jint id, jboolean catalog) {
    const auto submit = catalog ? client.hud_list_catalog : client.hud_list;
    const OpenDripHudModule row{static_cast<uint32_t>(id), 1, 1, 1, 1, "Flight", nullptr,
                                "High", "W", 0xff2288ffU, 0xff22dd44U};
    const OpenDripJvmHudListV1 list{sizeof(list), 0, 1000, 1.4f, 0, 1, 1, &row, 1};
    return submit ? submit(&list) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_fireballWarningListPixels(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(warning_list_pixels.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, warning_list_pixels.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_stopClient(JNIEnv*, jclass) {
    return client.stop ? client.stop() : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule3(JNIEnv*, jclass, jint mode, jint distance, jint flags) {
    OpenDripJvmModule3V1 settings{};
    settings.size = sizeof(settings);
    settings.enabled = 1;
    settings.mode = mode;
    settings.distance_limit = distance;
    settings.red = 1.0f;
    settings.fixed_rgb = 1;
    settings.scale_adjustment = 1.0f;
    settings.distance_adjustment = 1.0f;
    settings.hide_onscreen = (flags & 1) != 0;
    settings.show_invisible = (flags & 2) != 0;
    return client.set_module3 ? client.set_module3(mode == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_module3Pixels(JNIEnv* env, jclass) {
    std::array<GLubyte, width * warning_height * 4> pixels{};
    glReadPixels(0, 0, width, warning_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    std::array<jint, 5> bounds{0, width, warning_height, -1, -1};
    for (int y = 0; y < warning_height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto offset = 4 * ((warning_height - y - 1) * width + x);
            const auto red = pixels[offset];
            if (red < 32 || red <= 2 * pixels[offset + 1] || red <= 2 * pixels[offset + 2]) {
                continue;
            }
            ++bounds[0];
            bounds[1] = std::min(bounds[1], x);
            bounds[2] = std::min(bounds[2], y);
            bounds[3] = std::max(bounds[3], x);
            bounds[4] = std::max(bounds[4], y);
        }
    }
    const auto size = static_cast<jsize>(bounds.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, bounds.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_module3Color(JNIEnv* env, jclass, jint x, jint y) {
    std::array<jint, 5> sample{x, y};
    if (x >= 0 && x < width && y >= 0 && y < warning_height) {
        std::array<GLubyte, 4> pixel{};
        glReadPixels(x, warning_height - y - 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
        std::copy_n(pixel.begin(), 3, sample.begin() + 2);
    } else {
        ScreenEquipmentPixels pixels{};
        glReadPixels(0, 0, width, warning_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        // A negative x can select the strongest red sample below a supplied alpha bound.
        const bool limit_alpha = x < 0 && y >= 0;
        for (std::size_t index = 0; index < pixels.size(); index += 4) {
            const auto* pixel = &pixels[index];
            if (pixel[0] > sample[2] && pixel[1] == 0 && pixel[2] == 0 &&
                (!limit_alpha || (pixel[3] > 0 && pixel[3] <= y))) {
                sample = {static_cast<jint>(index / 4 % width),
                          warning_height - 1 - static_cast<jint>(index / (4 * width)), pixel[0], 0, 0};
            }
        }
    }
    if (glGetError() != GL_NO_ERROR) {
        sample.fill(-1);
    }
    const auto size = static_cast<jsize>(sample.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, sample.data());
    }
    return result;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_prepareModule3LineState(JNIEnv*, jclass, jboolean legacy) {
    glLineWidth(2.0f);
    glEnable(GL_LINE_SMOOTH);
    if (legacy) {
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glTranslatef(1, 2, 3);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glScalef(2, 3, 4);
        glMatrixMode(GL_TEXTURE);
    }
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_exchangeLineSmoothing(JNIEnv*, jclass, jint enabled) {
    const auto previous = glIsEnabled(GL_LINE_SMOOTH);
    if (enabled >= 0) {
        (enabled ? glEnable : glDisable)(GL_LINE_SMOOTH);
    }
    return previous;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_module3LineStateRestored(JNIEnv*, jclass, jboolean legacy) {
    GLboolean depth_write = GL_TRUE;
    GLfloat line_width = 0;
    GLint rgb_equation = 0;
    GLint alpha_equation = 0;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_write);
    glGetFloatv(GL_LINE_WIDTH, &line_width);
    glGetIntegerv(0x8009, &rgb_equation); // GL_BLEND_EQUATION_RGB
    glGetIntegerv(0x883d, &alpha_equation); // GL_BLEND_EQUATION_ALPHA
    if (!glIsEnabled(GL_DEPTH_TEST) || depth_write || !glIsEnabled(GL_LINE_SMOOTH) || line_width != 2.0f ||
        rgb_equation != static_cast<GLint>(expected_glyph_blend_equation) ||
        alpha_equation != static_cast<GLint>(expected_glyph_blend_equation)) {
        return JNI_FALSE;
    }
    if (!legacy) {
        return JNI_TRUE;
    }
    GLint mode = 0;
    std::array<GLdouble, 16> model{}, projection{};
    glGetIntegerv(GL_MATRIX_MODE, &mode);
    glGetDoublev(GL_MODELVIEW_MATRIX, model.data());
    glGetDoublev(GL_PROJECTION_MATRIX, projection.data());
    constexpr std::array<GLdouble, 16> expected_model{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1};
    constexpr std::array<GLdouble, 16> expected_projection{2, 0, 0, 0, 0, 3, 0, 0, 0, 0, 4, 0, 0, 0, 0, 1};
    return mode == GL_TEXTURE && model == expected_model && projection == expected_projection;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_beginModule3UnbobbedMatrices(JNIEnv*, jclass) {
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-0.1, 0.1, -0.1, 0.1, 0.1, 100.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    module3_forward_camera_transforms = true;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_endModule3UnbobbedMatrices(JNIEnv*, jclass) {
    module3_forward_camera_transforms = false;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_setModule14(JNIEnv*, jclass, jint flags) {
    OpenDripJvmModule14V1 settings{};
    settings.size = sizeof(settings);
    settings.enabled = 1;
    settings.polygon_offset = (flags & 1) != 0;
    settings.tint = (flags & 2) != 0;
    settings.visible_red = 1.0f;
    settings.occluded_blue = 1.0f;
    return client.set_module14 ? client.set_module14(flags == -1 ? nullptr : &settings) : OPENDRIP_NOT_STARTED;
}

extern "C" JNIEXPORT jfloatArray JNICALL Java_Fixture_module14GlState(JNIEnv* env, jclass) {
    std::array<jfloat, 8> state{};
    state[0] = glIsEnabled(GL_POLYGON_OFFSET_FILL) == GL_TRUE ? 1.0f : 0.0f;
    state[1] = glIsEnabled(GL_LIGHTING) == GL_TRUE ? 1.0f : 0.0f;
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &state[2]);
    glGetFloatv(GL_POLYGON_OFFSET_UNITS, &state[3]);
    glGetFloatv(GL_CURRENT_COLOR, &state[4]);
    const auto size = static_cast<jsize>(state.size());
    const auto result = env->NewFloatArray(size);
    if (result) {
        env->SetFloatArrayRegion(result, 0, size, state.data());
    }
    return result;
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11_nglScalef(JNIEnv*, jclass, jfloat x,
                                                                        jfloat y, jfloat z, jlong) {
    glScalef(x, y, z);
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11_nglColor3f(JNIEnv*, jclass, jfloat r,
                                                                         jfloat g, jfloat b, jlong) {
    glColor3f(r, g, b);
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11_nglColor4f(JNIEnv*, jclass, jfloat r, jfloat g,
                                                                         jfloat b, jfloat a, jlong) {
    glColor4f(r, g, b, a);
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11_nglEnable(JNIEnv*, jclass, jint capability, jlong) {
    glEnable(static_cast<GLenum>(capability));
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11_nglDisable(JNIEnv*, jclass, jint capability, jlong) {
    glDisable(static_cast<GLenum>(capability));
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_configureTimingSurface(
    JNIEnv*, jclass, jint w, jint h, jboolean full_scene) {
    if (!surface && w > 0 && w <= 3840 && h > 0 && h <= 2160) {
        timing_size = {w, h};
        timing_full_scene = full_scene != JNI_FALSE;
    }
}

// One timestamp pair per fixture swap. Cache the procedures and allocate names
// before pacing starts. Read all results after the last submission completes.
struct HudTimingQueries {
    using Stamp = void (APIENTRY*)(GLuint, GLenum);
    using Read = void (APIENTRY*)(GLuint, GLenum, std::uint64_t*);
    using Generate = void (APIENTRY*)(GLsizei, GLuint*);
    using Release = void (APIENTRY*)(GLsizei, const GLuint*);

    template<class T>
    static T resolve(const char* name) {
        const auto p = reinterpret_cast<std::intptr_t>(wglGetProcAddress(name));
        return p >= -1 && p <= 3 ? nullptr : reinterpret_cast<T>(p);
    }

    std::array<GLuint, 8192> names{};
    int count = 0;
    int used = 0;
    Stamp stamp = nullptr;
    Read read = nullptr;
    Release release = nullptr;
    void reset() {
        if (count) release(count, names.data());
        count = used = 0;
    }
};
static HudTimingQueries timing_queries;

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_prepareTimingQueries(JNIEnv*, jclass, jint frames) {
    auto& q = timing_queries;
    if (!surface || graphics_mode != GraphicsMode::frame_timing || q.count || frames < 1 ||
        static_cast<std::size_t>(frames) > q.names.size() / 2) return JNI_FALSE;
    const auto generate = q.resolve<HudTimingQueries::Generate>("glGenQueries");
    q.stamp = q.resolve<HudTimingQueries::Stamp>("glQueryCounter");
    q.read = q.resolve<HudTimingQueries::Read>("glGetQueryObjectui64v");
    q.release = q.resolve<HudTimingQueries::Release>("glDeleteQueries");
    if (!generate || !q.stamp || !q.read || !q.release) return JNI_FALSE;
    q.count = frames * 2;
    generate(q.count, q.names.data());
    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_stampTimingQuery(JNIEnv*, jclass) {
    auto& q = timing_queries;
    if (q.used < q.count) q.stamp(q.names[q.used++], 0x8e28); // GL_TIMESTAMP
}

extern "C" JNIEXPORT jlongArray JNICALL Java_Fixture_readTimingQueries(JNIEnv* env, jclass) {
    auto& q = timing_queries;
    if (!q.count || q.used != q.count) return nullptr;
    std::array<jlong, 4096> elapsed{};
    const auto frames = q.count / 2;
    for (int i = 0; i < frames; ++i) {
        std::uint64_t start = 0, end = 0;
        q.read(q.names[i * 2], 0x8866, &start); // GL_QUERY_RESULT
        q.read(q.names[i * 2 + 1], 0x8866, &end);
        elapsed[i] = end >= start ? static_cast<jlong>(end - start) : -1;
    }
    q.reset();
    const auto result = env->NewLongArray(frames);
    if (result) env->SetLongArrayRegion(result, 0, frames, elapsed.data());
    return result;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_timingMotion(JNIEnv*, jclass, jint count) {
    // Only send synchronous messages to this fixture's hidden window. No physical input.
    if (!surface || graphics_mode != GraphicsMode::frame_timing) return;
    for (int i = 0; i < count; ++i) {
        SendMessageW(surface->window(), WM_MOUSEMOVE, 0,
                     MAKELPARAM(timing_size[0] / 2 + 1 + (i & 7), timing_size[1] / 2));
    }
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_finishTimingBatch(JNIEnv*, jclass) {
    if (surface && graphics_mode == GraphicsMode::frame_timing) glFinish();
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_timingWait(JNIEnv*, jclass, jlong ns) {
    if (!timing_timer || ns <= 0) return JNI_FALSE;
    LARGE_INTEGER due{};
    due.QuadPart = -(ns + 99) / 100;
    return SetWaitableTimer(timing_timer, &due, 0, nullptr, nullptr, FALSE) &&
           WaitForSingleObject(timing_timer, INFINITE) == WAIT_OBJECT_0;
}

extern "C" JNIEXPORT jstring JNICALL Java_Fixture_timingGraphicsInfo(JNIEnv* env, jclass) {
    if (!surface || graphics_mode != GraphicsMode::frame_timing) {
        return env->NewStringUTF("no timing context");
    }
    const auto text = [](GLenum name) {
        const auto* value = glGetString(name);
        return value ? reinterpret_cast<const char*>(value) : "unknown";
    };
    GLint viewport[4]{};
    glGetIntegerv(GL_VIEWPORT, viewport);
    const std::string result = std::string(text(GL_VENDOR)) + " | " + text(GL_RENDERER) + " | " + text(GL_VERSION) +
                               " | " + std::to_string(viewport[2]) + "x" + std::to_string(viewport[3]);
    return env->NewStringUTF(result.c_str());
}

extern "C" JNIEXPORT jlong JNICALL Java_Fixture_startGraphics(
    JNIEnv*, jclass, jint mode, jboolean core_42, jboolean compatibility_profile) {
    graphics_mode = static_cast<GraphicsMode>(mode);
    hud_viewport_size = {};
    capture_inventory_pixels = false;
    if (graphics_mode == GraphicsMode::panel_history) {
        measure_panel_history_clip(1.0f);
    }
    int target_width = graphics_mode == GraphicsMode::radar ? radar_width : width;
    int target_height = graphics_mode == GraphicsMode::standard ? height : tall_height;
    if (graphics_mode == GraphicsMode::frame_timing) {
        target_width = timing_size[0];
        target_height = timing_size[1];
    }
    const bool depth = graphics_mode == GraphicsMode::trajectory || graphics_mode == GraphicsMode::dropped_items ||
                       graphics_mode == GraphicsMode::frame_timing;
    if (graphics_mode == GraphicsMode::fireball_warning || graphics_mode == GraphicsMode::trajectory ||
        graphics_mode == GraphicsMode::bed_labels || graphics_mode == GraphicsMode::dropped_items) {
        target_height = warning_height;
    }
    if (graphics_mode == GraphicsMode::panel_history_scissor) {
        target_width = panel_history_scissor_width;
        target_height = panel_history_scissor_height;
    }
    if (graphics_mode == GraphicsMode::panel_badge) {
        target_width = 320;
        target_height = 1240;
    }
    surface = new (std::nothrow) WglSurface;
    if (surface && surface->open(target_width, target_height, depth ? 24 : 0, core_42 != JNI_FALSE)) {
        if (compatibility_profile) {
            surface->use_compatibility_profile();
        }
        const auto* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        if (version && (graphics_mode == GraphicsMode::fixed_function || version[0] >= '4' ||
                        (version[0] == '3' && version[2] >= '3'))) {
            glViewport(0, 0, target_width, target_height);
            glReadBuffer(GL_BACK);
            glDisable(GL_DITHER);
            if (graphics_mode == GraphicsMode::frame_timing) {
                // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION. Older systems fall back to Java parking.
                timing_timer = CreateWaitableTimerExW(nullptr, nullptr, 0x2, TIMER_MODIFY_STATE | SYNCHRONIZE);
            }
            if (graphics_mode == GraphicsMode::panel_history_scissor) {
                panel_history_scissor_probe.initialize();
            }
            return (static_cast<jlong>(target_width) << 32) | target_height;
        }
    }
    delete surface;
    surface = nullptr;
    return 0;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_setHudViewport(JNIEnv*, jclass, jint width, jint height) {
    hud_viewport_size = {width, height};
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_expectHudSwapViewport(JNIEnv*, jclass, jint width, jint height) {
    next_hud_viewport = std::array<GLint, 4>{0, 0, width, height};
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_beginHudWindowProbe(JNIEnv* env, jclass) {
    using Generate = void (APIENTRY*)(GLsizei, GLuint*);
    using Attach = void (APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint);
    using Check = GLenum (APIENTRY*)(GLenum);
    using Probe = HudWindowProbe;
    const auto bind = reinterpret_cast<WorldFramebufferProbe::Bind>(
        reinterpret_cast<void*>(wglGetProcAddress("glBindFramebuffer")));
    const auto remove = reinterpret_cast<WorldFramebufferProbe::Delete>(
        reinterpret_cast<void*>(wglGetProcAddress("glDeleteFramebuffers")));
    const auto generate = reinterpret_cast<Generate>(reinterpret_cast<void*>(wglGetProcAddress("glGenFramebuffers")));
    const auto attach = reinterpret_cast<Attach>(reinterpret_cast<void*>(wglGetProcAddress("glFramebufferTexture2D")));
    const auto check = reinterpret_cast<Check>(reinterpret_cast<void*>(wglGetProcAddress("glCheckFramebufferStatus")));
    if (!surface || hud_window_probe || !bind || !remove || !generate || !attach || !check) {
        return nullptr;
    }
    Probe probe{bind, remove};
    probe.host = Probe::capture();
    GLint host_texture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &host_texture);
    generate(static_cast<GLsizei>(probe.framebuffers.size()), probe.framebuffers.data());
    glGenTextures(static_cast<GLsizei>(probe.textures.size()), probe.textures.data());
    bool complete = true;
    for (std::size_t i = 0; i < probe.framebuffers.size(); ++i) {
        if (!probe.framebuffers[i] || !probe.textures[i]) {
            complete = false;
            break;
        }
        bind(Probe::framebuffer_target, probe.framebuffers[i]);
        glBindTexture(GL_TEXTURE_2D, probe.textures[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        attach(Probe::framebuffer_target, Probe::color_attachment, GL_TEXTURE_2D, probe.textures[i], 0);
        if (i == 0 && probe.textures.back()) {
            glBindTexture(GL_TEXTURE_2D, probe.textures.back());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexImage2D(GL_TEXTURE_2D, 0, 0x88f0, 16, 16, 0, 0x84f9, 0x84fa, nullptr); // GL_DEPTH24_STENCIL8
            attach(Probe::framebuffer_target, 0x821a, GL_TEXTURE_2D, probe.textures.back(), 0);
        }
        glDrawBuffer(Probe::color_attachment);
        glReadBuffer(Probe::color_attachment);
        complete = complete && check(Probe::framebuffer_target) == 0x8cd5;
    }
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(host_texture));
    bind(Probe::draw_target, static_cast<GLuint>(probe.host.draw));
    bind(Probe::read_target, static_cast<GLuint>(probe.host.read));
    if (!complete || !probe.textures.back() || glGetError() != GL_NO_ERROR) {
        probe.finish();
        return nullptr;
    }

    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    const auto display = MonitorFromWindow(surface->window(), MONITOR_DEFAULTTONEAREST);
    const bool have_mode = GetMonitorInfoW(display, reinterpret_cast<LPMONITORINFO>(&monitor)) &&
                           EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode);
    const jint hz = have_mode && mode.dmDisplayFrequency > 0 ? static_cast<jint>(mode.dmDisplayFrequency) : 320;
    const std::array<jint, 3> values{static_cast<jint>(probe.framebuffers[0]), static_cast<jint>(probe.framebuffers[1]),
                                     1000 / hz};
    const auto result = env->NewIntArray(static_cast<jsize>(values.size()));
    if (!result) {
        probe.finish();
        return nullptr;
    }
    env->SetIntArrayRegion(result, 0, static_cast<jsize>(values.size()), values.data());
    hud_window_probe.emplace(probe);
    return result;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_seedHudWindowProbe(JNIEnv*, jclass) {
    if (hud_window_probe) {
        hud_window_probe->seed();
    }
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_beginHudWindowSceneProbe(JNIEnv*, jclass) {
    if (!hud_window_probe || hud_window_probe->scene_stencil) {
        return JNI_FALSE;
    }
    hud_window_probe->scene_stencil = WorldStencilProbe::begin();
    if (!hud_window_probe->scene_stencil) {
        return JNI_FALSE;
    }
    hud_window_probe->scene_stencil->expected = {{{GL_NEVER, 0, 0x6f, 0x3c, GL_KEEP, GL_INCR, GL_REPLACE},
                                                {GL_NOTEQUAL, 0, 0x93, 0x5a, GL_ZERO, GL_DECR, GL_INVERT}}};
    return JNI_TRUE;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_hudWindowSwapStencil(JNIEnv* env, jclass) {
    if (!hud_window_probe || !hud_window_probe->scene_stencil || !hud_window_probe->forwarded) {
        return nullptr;
    }
    const auto& probe = *hud_window_probe;
    const auto length = static_cast<jsize>(probe.seeded_stencil.size());
    const auto result = env->NewIntArray(2 * length);
    if (result) {
        env->SetIntArrayRegion(result, 0, length, probe.seeded_stencil.data());
        env->SetIntArrayRegion(result, length, length, probe.forwarded_stencil.data());
    }
    return result;
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_Fixture_hudWindowSwapState(JNIEnv* env, jclass) {
    if (!hud_window_probe || !hud_window_probe->forwarded) {
        return nullptr;
    }
    const auto& [viewport, depth, draw, read] = *hud_window_probe->forwarded;
    const std::array<jdouble, 7> values{static_cast<jdouble>(viewport[0]), static_cast<jdouble>(viewport[1]),
        static_cast<jdouble>(viewport[2]), static_cast<jdouble>(viewport[3]), depth,
        static_cast<jdouble>(draw), static_cast<jdouble>(read)};
    const auto result = env->NewDoubleArray(static_cast<jsize>(values.size()));
    if (result) {
        env->SetDoubleArrayRegion(result, 0, static_cast<jsize>(values.size()), values.data());
    }
    return result;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_endHudWindowProbe(JNIEnv*, jclass) {
    if (hud_window_probe) {
        hud_window_probe->finish();
        hud_window_probe.reset();
    }
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_prepareGraphics(
    JNIEnv*, jclass, jboolean unread, jboolean open_panel, jboolean gray_background, jboolean mask_green) {
    glDisable(GL_SCISSOR_TEST);
    const bool trajectory = graphics_mode == GraphicsMode::trajectory;
    const bool drops = graphics_mode == GraphicsMode::dropped_items;
    const bool world_viewport = trajectory || drops;
    const bool test_gl_state = graphics_mode == GraphicsMode::radar || graphics_mode == GraphicsMode::fireball_warning ||
                               graphics_mode == GraphicsMode::bed_labels;
    if (test_gl_state) {
        glDrawBuffer(GL_BACK);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    gray_screen_background = gray_background != JNI_FALSE;
    const float clear = gray_screen_background ? screen_overlay_gray / 255.0f : 0.0f;
    glClearColor(clear, capture_inventory_pixels ? 1.0f : clear, clear, 0);
    if (world_viewport) {
        glDrawBuffer(GL_BACK);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(GL_TRUE);
        glClearDepth(1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_DST_COLOR);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
        if (expected_glyph_blend_equation != glyph_blend_add) {
            set_glyph_blend_equation(glyph_blend_add);
        }
        if (drops) {
            inspect_glyph_winding = false;
            glReadBuffer(GL_BACK);
            glDisable(GL_CULL_FACE);
            glCullFace(GL_FRONT);
            glFrontFace(GL_CW);
        } else {
            glEnable(GL_CULL_FACE);
        }
    } else {
        glClear(GL_COLOR_BUFFER_BIT);
    }
    if (test_gl_state) {
        // The HUD preserves this selection, and the fixture inspects the back buffer.
        glDrawBuffer(GL_FRONT_AND_BACK);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_DST_COLOR);
    }
    frame_color_mask.fill(GL_TRUE);
    if (mask_green) {
        frame_color_mask[1] = GL_FALSE;
    } else if (drops) {
        frame_color_mask[3] = GL_FALSE;
    }
    if (test_gl_state || drops) {
        const auto [red, green, blue, alpha] = frame_color_mask;
        glColorMask(red, green, blue, alpha);
    }
    if (drops) {
        frame_scissor = {3, 4, width - 6, warning_height - 8};
    } else {
        RECT extent{};
        if (surface) {
            GetClientRect(surface->window(), &extent);
        }
        frame_scissor = {0, 0, static_cast<GLint>(extent.right), static_cast<GLint>(extent.bottom)};
    }
    glScissor(frame_scissor[0], frame_scissor[1], frame_scissor[2], frame_scissor[3]);
    glEnable(GL_SCISSOR_TEST);
    if (graphics_mode == GraphicsMode::panel_history_scissor) {
        panel_history_scissor_probe.seed();
    }
    frame_viewport = world_viewport ? std::array<GLint, 4>{0, 0, width, warning_height} : frame_scissor;
    if (!world_viewport && hud_viewport_size[0] > 0 && hud_viewport_size[1] > 0) {
        frame_viewport[2] = hud_viewport_size[0];
        frame_viewport[3] = hud_viewport_size[1];
    }
    const auto [x, y, viewport_width, viewport_height] = frame_viewport;
    glViewport(x, y, viewport_width, viewport_height);
    visible_pixels = -1;
    notice_pixels = 0;
    notice_icon_pixels = empty_notice_icon_pixels;
    hud_green_runs.fill(-1);
    module_pixels = 0;
    module_left = width;
    hud_rightmost = -2;
    hud_green_bounds.fill(-1);
    scene_pixels = 0;
    header_pixels = 0;
    fps_left = width;
    unread_pixels = 0;
    inventory_span = 0;
    inventory_pixels.fill(-1);
    panel_count_pixels = 0;
    panel_history_pixels.fill(0);
    panel_history_red_intensity = 0;
    panel_history_scissor_pixels.fill(-1);
    panel_chrome_pixels.fill(0);
    radar_pixels.fill(0);
    warning_pixels.fill(0);
    warning_list_pixels.fill(0);
    bed_label_pixels.fill(0);
    dropped_item_pixels.fill(0);
    dropped_item_depth_write = false;
    dropped_terminal_clear.reset();
    inspect_world_subviewport = false;
    dropped_item_alpha_probe.reset();
    trajectory_pixels.fill(0);
    trajectory_outside_viewport = 0;
    player_tag_pixels.fill(0);
    equipment_white_pixels = 0;
    equipment_chain_pixels = 0;
    equipment_color_pixels.fill(0);
    capture_screen_equipment = false;
    screen_equipment_pixels.reset();
    hud_scene_layer = {};
    associated_cyan_pixels = 0;
    associated_bottom = warning_height;
    inspect_trajectory_depth = false;
    expected_trajectory_depth_function = GL_LEQUAL;
    trajectory_depth_pixels = -1;
    inspect_unread = unread != JNI_FALSE;
    inspect_open_panel = open_panel != JNI_FALSE;
    return glIsEnabled(GL_CULL_FACE);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_graphicsPixels(JNIEnv*, jclass) {
    return visible_pixels;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_hudBackgroundRun(JNIEnv*, jclass) {
    return hud_background_run;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_seedClearValues(JNIEnv*, jclass, jdouble depth) {
    glClearColor(0.125f, 0.25f, 0.375f, 0.5f);
    glClearDepth(depth);
}

extern "C" JNIEXPORT jdoubleArray JNICALL Java_Fixture_clearValues(JNIEnv* env, jclass) {
    std::array<GLfloat, 4> color{};
    GLdouble depth = 0;
    glGetFloatv(GL_COLOR_CLEAR_VALUE, color.data());
    glGetDoublev(GL_DEPTH_CLEAR_VALUE, &depth);
    const std::array<jdouble, 5> values{color[0], color[1], color[2], color[3], depth};
    const auto result = env->NewDoubleArray(static_cast<jsize>(values.size()));
    if (result) {
        env->SetDoubleArrayRegion(result, 0, static_cast<jsize>(values.size()), values.data());
    }
    return result;
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_probeHudDrawBuffers(JNIEnv*, jclass, jboolean seed) {
    constexpr GLenum draw_buffer0 = 0x8825;
    constexpr std::array<GLenum, 4> expected{GL_NONE, GL_FRONT_LEFT, GL_NONE, GL_BACK_LEFT};
    if (seed) {
        using DrawBuffers = void(APIENTRY*)(GLsizei, const GLenum*);
        const auto set = reinterpret_cast<DrawBuffers>(reinterpret_cast<void*>(wglGetProcAddress("glDrawBuffers")));
        if (!set) {
            return JNI_FALSE;
        }
        set(static_cast<GLsizei>(expected.size()), expected.data());
    }

    std::array<GLenum, expected.size()> actual{};
    for (GLuint index = 0; index < actual.size(); ++index) {
        GLint value = GL_NONE;
        glGetIntegerv(draw_buffer0 + index, &value);
        actual[index] = static_cast<GLenum>(value);
    }
    if (!seed) {
        glDrawBuffer(GL_BACK);
    }
    return glGetError() == GL_NO_ERROR && actual == expected;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_noticePixels(JNIEnv*, jclass) {
    return notice_pixels;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_noticeIconPixels(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(notice_icon_pixels.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, notice_icon_pixels.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_modulePixels(JNIEnv*, jclass, jboolean left) {
    return left ? module_left : module_pixels;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_hudListCoverage(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(hud_list_coverage.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, hud_list_coverage.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_hudRightmost(JNIEnv*, jclass) {
    return hud_rightmost;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_hudGreenBounds(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(hud_green_bounds.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, hud_green_bounds.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_hudProgressAlpha(JNIEnv* env, jclass, jint right, jint bottom) {
    constexpr int sample_width = 8;
    constexpr int sample_height = 5;
    constexpr jsize count = sample_width * sample_height;
    std::array<GLubyte, count * 4> rgba{};
    glReadPixels(right - 6, bottom - 2, sample_width, sample_height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    std::array<jint, count> alpha{};
    if (glGetError() == GL_NO_ERROR) {
        for (jsize index = 0; index < count; ++index) {
            alpha[index] = rgba[index * 4 + 3];
        }
    } else {
        alpha.fill(-1);
    }
    const auto result = env->NewIntArray(count);
    if (result) {
        env->SetIntArrayRegion(result, 0, count, alpha.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_hudGreenRuns(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(hud_green_runs.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, hud_green_runs.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_headerPixels(JNIEnv*, jclass, jboolean fps) {
    return fps ? fps_left : header_pixels;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_unreadPixels(JNIEnv*, jclass) {
    return unread_pixels;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_inventorySpan(JNIEnv*, jclass) {
    return inventory_span;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_enableInventoryPixels(JNIEnv*, jclass) {
    capture_inventory_pixels = graphics_mode == GraphicsMode::inventory;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_inventoryPixels(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(inventory_pixels.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, inventory_pixels.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_panelCountPixels(JNIEnv*, jclass) {
    return panel_count_pixels;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_panelBadgePixels(
    JNIEnv* env, jclass, jint left, jint top, jint sample_width, jint sample_height) {
    RECT bounds{};
    if (graphics_mode != GraphicsMode::panel_badge || !surface || !GetClientRect(surface->window(), &bounds) ||
        left < 0 || top < 0 || sample_width <= 0 || sample_height <= 0 ||
        left > bounds.right - sample_width || top > bounds.bottom - sample_height) {
        return nullptr;
    }

    const auto size = sample_width * sample_height;
    std::vector<std::array<GLubyte, 4>> rgba(size);
    glReadPixels(left, bounds.bottom - top - sample_height, sample_width, sample_height,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    if (glGetError() != GL_NO_ERROR) {
        return nullptr;
    }

    std::vector<jint> rgb;
    rgb.reserve(size);
    for (const auto& [r, g, b, a] : rgba) {
        rgb.push_back((r << 16) | (g << 8) | b);
    }
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, rgb.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_panelHistoryPixels(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(panel_history_pixels.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, panel_history_pixels.data());
    }
    return result;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_panelHistoryRedIntensity(JNIEnv*, jclass) {
    return panel_history_red_intensity;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_panelHistoryScissorPixels(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(panel_history_scissor_pixels.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, panel_history_scissor_pixels.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_panelHistoryScissorState(JNIEnv* env, jclass) {
    std::array<jint, 10> state{};
    std::array<GLint, 4> box{};
    state[0] = glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_SCISSOR_BOX, box.data());
    std::copy(box.begin(), box.end(), state.begin() + 1);
    jsize size = 5;
    const auto& probe = panel_history_scissor_probe;
    if (probe.supported && probe.get_box && probe.is_enabled) {
        state[5] = probe.is_enabled(GL_SCISSOR_TEST, 1);
        probe.get_box(GL_SCISSOR_BOX, 1, box.data());
        std::copy(box.begin(), box.end(), state.begin() + 6);
        size = static_cast<jsize>(state.size());
    }
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, state.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_panelChromePixels(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(panel_chrome_pixels.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, panel_chrome_pixels.data());
    }
    return result;
}

extern "C" JNIEXPORT jintArray JNICALL Java_Fixture_radarPixels(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(radar_pixels.size());
    const auto result = env->NewIntArray(size);
    if (result) {
        env->SetIntArrayRegion(result, 0, size, radar_pixels.data());
    }
    return result;
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_clipRadarFrame(JNIEnv*, jclass) {
    frame_scissor = clipped_radar_scissor;
    glScissor(frame_scissor[0], frame_scissor[1], frame_scissor[2], frame_scissor[3]);
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_createSceneTexture(JNIEnv*, jclass, jboolean cube, jboolean translucent) {
    auto& scene_texture = scene_textures[translucent ? 2 : cube != JNI_FALSE];
    if (!surface || scene_texture) {
        return static_cast<jint>(scene_texture);
    }
    constexpr GLenum cube_map = 0x8513;
    constexpr GLenum cube_map_binding = 0x8514;
    constexpr GLenum cube_map_positive_x = 0x8515;
    const GLenum target = cube ? cube_map : GL_TEXTURE_2D;
    GLint previous = 0;
    glGetIntegerv(cube ? cube_map_binding : GL_TEXTURE_BINDING_2D, &previous);
    glGenTextures(1, &scene_texture);
    glBindTexture(target, scene_texture);
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    const GLubyte color[]{255, 0, 255, static_cast<GLubyte>(translucent ? 64 : 255)};
    if (graphics_mode == GraphicsMode::frame_timing && timing_full_scene && !cube && !translucent) {
        // Populate the source once outside all timed submissions. No per-frame CPU uploads.
        const auto [w, h] = timing_size;
        std::vector<GLubyte> pixels;
        try {
            pixels.resize(static_cast<std::size_t>(w) * h * 4);
        } catch (const std::bad_alloc&) {
            glBindTexture(target, static_cast<GLuint>(previous));
            glDeleteTextures(1, &scene_texture);
            scene_texture = 0;
            return 0;
        }
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const auto i = (y * w + x) * 4;
                pixels[i] = static_cast<GLubyte>(x);
                pixels[i + 1] = static_cast<GLubyte>(y);
                pixels[i + 2] = static_cast<GLubyte>(x ^ y);
                pixels[i + 3] = 255;
            }
        }
        glTexImage2D(target, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    } else {
        glTexImage2D(cube ? cube_map_positive_x : target, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, color);
    }
    glBindTexture(target, static_cast<GLuint>(previous));
    return static_cast<jint>(scene_texture);
}

extern "C" JNIEXPORT jboolean JNICALL Java_Fixture_sceneTextureObject(JNIEnv*, jclass, jint texture) {
    return glIsTexture(static_cast<GLuint>(texture)) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_scenePixels(JNIEnv*, jclass) {
    return scene_pixels;
}

extern "C" JNIEXPORT jint JNICALL Java_Fixture_graphicsError(JNIEnv*, jclass, jboolean seed) {
    if (seed) {
        glEnable(0);
        return 0;
    }
    return static_cast<jint>(glGetError());
}

extern "C" JNIEXPORT void JNICALL Java_Fixture_stopGraphics(JNIEnv*, jclass) {
    timing_queries.reset();
    if (timing_timer) {
        CloseHandle(timing_timer);
        timing_timer = nullptr;
    }
    next_hud_viewport.reset();
    inject_module1_key(false);
    inject_fixture_mouse(false, false);
    inject_fixture_mouse(true, false);
    trace_module1_keys = false;
    module1_key_event_count = 0;
    trace_module33_inputs = false;
    module33_inputs = {};
    trace_secondary_clicks = false;
    secondary_click_fields = 0;
    secondary_down_callback_delay = 0;
    release_window_messages();
    if (scene_textures[0] || scene_textures[1] || scene_textures[2]) {
        glDeleteTextures(static_cast<GLsizei>(scene_textures.size()), scene_textures.data());
        scene_textures = {};
    }
    delete surface;
    surface = nullptr;
    input_window = nullptr;
    original_window_proc = nullptr;
    forwarded_window_messages = 0;
}
#endif

#if defined(FIXTURE_lwjgl64)

namespace {
jint legacy_clear_calls;
jint legacy_texture_calls;
jfloat legacy_translation_z;
jfloat legacy_rotation_angle;
std::array<jfloat, 160> camera_transforms;
std::size_t camera_transform_size;

void record_camera_transform(jfloat operation, jfloat angle, jfloat x, jfloat y, jfloat z) {
    const std::array transform{operation, angle, x, y, z};
    if (camera_transform_size + transform.size() <= camera_transforms.size()) {
        std::copy(transform.begin(), transform.end(), camera_transforms.begin() + camera_transform_size);
        camera_transform_size += transform.size();
    }
}
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11_nglBindTexture(JNIEnv*, jclass, jint, jint, jlong) {
    ++legacy_texture_calls;
}

extern "C" JNIEXPORT jint JNICALL Java_org_lwjgl_opengl_GL11_textureCalls(JNIEnv*, jclass) {
    return legacy_texture_calls;
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11_nglClear(JNIEnv*, jclass, jint mask, jlong) {
    ++legacy_clear_calls;
    if (wglGetCurrentContext()) {
        glClear(static_cast<GLbitfield>(mask));
    }
}

extern "C" JNIEXPORT jint JNICALL Java_org_lwjgl_opengl_GL11_clearCalls(JNIEnv*, jclass) {
    return legacy_clear_calls;
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11_nglTranslatef(
    JNIEnv*, jclass, jfloat x, jfloat y, jfloat z, jlong) {
    legacy_translation_z = z;
    record_camera_transform(0, 0, x, y, z);
    if (graphics_mode == GraphicsMode::fixed_function || module3_forward_camera_transforms) {
        glTranslatef(x, y, z);
    }
}

extern "C" JNIEXPORT jfloat JNICALL Java_org_lwjgl_opengl_GL11_translationZ(JNIEnv*, jclass) {
    return legacy_translation_z;
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11_nglRotatef(
    JNIEnv*, jclass, jfloat angle, jfloat x, jfloat y, jfloat z, jlong) {
    legacy_rotation_angle = angle;
    record_camera_transform(1, angle, x, y, z);
    if (module3_forward_camera_transforms) {
        glRotatef(angle, x, y, z);
    }
}

extern "C" JNIEXPORT jfloat JNICALL Java_org_lwjgl_opengl_GL11_rotationAngle(JNIEnv*, jclass) {
    return legacy_rotation_angle;
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11_resetCameraTransforms(JNIEnv*, jclass) {
    camera_transform_size = 0;
}

extern "C" JNIEXPORT jfloatArray JNICALL Java_org_lwjgl_opengl_GL11_cameraTransforms(JNIEnv* env, jclass) {
    const auto size = static_cast<jsize>(camera_transform_size);
    const auto result = env->NewFloatArray(size);
    if (result) {
        env->SetFloatArrayRegion(result, 0, size, camera_transforms.data());
    }
    return result;
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_WindowsContextImplementation_nSwapBuffers(
    JNIEnv* env, jclass, jobject peer) {
    auto* count = static_cast<jlong*>(env->GetDirectBufferAddress(peer));
    ++*count;
    inspect_back_buffer();
}

#elif defined(FIXTURE_glfw)

extern "C" __declspec(dllexport) void glfwSwapBuffers(jlong) {}

#elif defined(FIXTURE_lwjgl_opengl)

namespace {
jint clear_calls;
jint texture_calls;
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11C_glBindTexture(JNIEnv*, jclass, jint, jint) {
    ++texture_calls;
}

extern "C" JNIEXPORT jint JNICALL Java_org_lwjgl_opengl_GL11C_textureCalls(JNIEnv*, jclass) {
    return texture_calls;
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11C_glClear(JNIEnv*, jclass, jint mask) {
    ++clear_calls;
    if (wglGetCurrentContext()) {
        glClear(static_cast<GLbitfield>(mask));
    }
}

extern "C" JNIEXPORT jint JNICALL Java_org_lwjgl_opengl_GL11C_clearCalls(JNIEnv*, jclass) {
    return clear_calls;
}

#elif defined(FIXTURE_lwjgl)

namespace {

using Target = void (*)(jlong);
jlong calls;

void other(jlong) {}

}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GL11_nglTranslatef(
    JNIEnv*, jclass, jfloat x, jfloat y, jfloat z, jlong) {
    glTranslatef(x, y, z);
}

extern "C" JNIEXPORT void JNICALL Java_org_lwjgl_system_JNI_invokePV__JJ(
    JNIEnv*, jclass, jlong argument, jlong address) {
    Target target;
    static_assert(sizeof(target) == sizeof(address));
    std::memcpy(&target, &address, sizeof(target));
    inspect_back_buffer();
    target(argument);
    calls += argument;
}

extern "C" JNIEXPORT jlong JNICALL Java_org_lwjgl_system_JNI_address(JNIEnv*, jclass, jboolean swap) {
    if (swap) {
        return reinterpret_cast<jlong>(GetProcAddress(GetModuleHandleW(L"glfw.dll"), "glfwSwapBuffers"));
    }
    return reinterpret_cast<jlong>(&other);
}

extern "C" JNIEXPORT jlong JNICALL Java_org_lwjgl_system_JNI_calls(JNIEnv*, jclass) {
    return calls;
}

#endif
