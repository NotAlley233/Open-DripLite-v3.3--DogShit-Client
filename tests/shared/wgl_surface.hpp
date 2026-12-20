#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>

#include <cstdint>

class WglSurface {
public:
    bool open(int width, int height, BYTE depth_bits = 0, bool core_42 = false) {
        const WNDCLASSW wc{CS_OWNDC, DefWindowProcW, 0, 0, instance_, nullptr, nullptr, nullptr, nullptr, name_};
        registered_ = RegisterClassW(&wc) != 0;
        if (!registered_) {
            return false;
        }
        window_ = CreateWindowExW(0, name_, L"", WS_POPUP, 0, 0, width, height,
                                  nullptr, nullptr, instance_, nullptr);
        if (!window_) {
            return false;
        }
        dc_ = GetDC(window_);
        if (!dc_) {
            return false;
        }
        PIXELFORMATDESCRIPTOR pfd{};
        pfd.nSize = sizeof(pfd);
        pfd.nVersion = 1;
        pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        pfd.iPixelType = PFD_TYPE_RGBA;
        pfd.cColorBits = 32;
        pfd.cAlphaBits = 8;
        pfd.cDepthBits = depth_bits;
        const int format = ChoosePixelFormat(dc_, &pfd);
        if (!format || !SetPixelFormat(dc_, format, &pfd)) {
            return false;
        }
        context_ = wglCreateContext(dc_);
        return context_ && make_current() && (!core_42 || make_core_42());
    }

    ~WglSurface() {
        if (context_) {
            if (wglGetCurrentContext() == context_) {
                wglMakeCurrent(nullptr, nullptr);
            }
            wglDeleteContext(context_);
        }
        if (dc_) {
            ReleaseDC(window_, dc_);
        }
        if (window_) {
            DestroyWindow(window_);
        }
        if (registered_) {
            UnregisterClassW(name_, instance_);
        }
    }

    bool make_current() const { return wglMakeCurrent(dc_, context_) != FALSE; }
    bool use_compatibility_profile() { return make_profile(3, 3, 2); }
    HWND window() const { return window_; }

private:
    bool make_profile(int major, int minor, int mask) {
        const auto address = wglGetProcAddress("wglCreateContextAttribsARB");
        const auto value = reinterpret_cast<std::intptr_t>(address);
        if (value >= -1 && value <= 3) {
            return false;
        }
        using CreateContext = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
        const auto create = reinterpret_cast<CreateContext>(reinterpret_cast<void*>(address));
        const int attributes[]{0x2091, major, 0x2092, minor, 0x9126, mask, 0};
        const auto context = create(dc_, nullptr, attributes);
        if (!context || !wglMakeCurrent(dc_, context)) {
            if (context) {
                wglDeleteContext(context);
            }
            return false;
        }
        wglDeleteContext(context_);
        context_ = context;
        return true;
    }

    bool make_core_42() {
        if (!make_profile(4, 2, 1)) {
            return false;
        }
        GLint major = 0, minor = 0, profile = 0;
        glGetIntegerv(0x821b, &major); // GL_MAJOR_VERSION
        glGetIntegerv(0x821c, &minor); // GL_MINOR_VERSION
        glGetIntegerv(0x9126, &profile); // GL_CONTEXT_PROFILE_MASK
        return major == 4 && minor == 2 && (profile & 1) != 0;
    }

    static constexpr wchar_t name_[] = L"OpenDripOfflineHud";
    HINSTANCE instance_ = GetModuleHandleW(nullptr);
    bool registered_ = false;
    HWND window_ = nullptr;
    HDC dc_ = nullptr;
    HGLRC context_ = nullptr;
};
