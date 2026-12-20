#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace opendrip {

// Optional RGBA8 pixels from atlas-*.rgba8 files.
// The first eight bytes of each file are little-endian width and height.
struct OriginalFontAtlas {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;

    bool valid() const noexcept {
        return width != 0 && height != 0 &&
               rgba.size() == static_cast<std::size_t>(width) * height * 4;
    }
};

struct FontAtlasView {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    const std::uint8_t* rgba = nullptr;

    explicit operator bool() const noexcept { return rgba != nullptr; }
};

namespace original_font_atlas_detail {

namespace fs = std::filesystem;

inline std::wstring environment(const wchar_t* name) {
    const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (size == 0) {
        return {};
    }
    std::wstring value(size, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), size);
    if (written == 0 || written >= size) {
        return {};
    }
    value.resize(written);
    return value;
}

inline std::uint32_t atlas_dimension(const std::uint8_t* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) |
           (static_cast<std::uint32_t>(bytes[3]) << 24);
}

inline bool read_atlas(const fs::path& path, std::uint32_t width, std::uint32_t height,
                       OriginalFontAtlas& atlas) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return false;
    }
    std::uint8_t header[8]{};
    if (!stream.read(reinterpret_cast<char*>(header), sizeof(header))) {
        return false;
    }
    if (atlas_dimension(header) != width || atlas_dimension(header + 4) != height) {
        return false;
    }
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(width) * height * 4);
    if (!stream.read(reinterpret_cast<char*>(rgba.data()), static_cast<std::streamsize>(rgba.size()))) {
        return false;
    }
    atlas.width = width;
    atlas.height = height;
    atlas.rgba = std::move(rgba);
    return true;
}

inline bool read_embedded_atlas_from(HMODULE module, int id, std::uint32_t width, std::uint32_t height,
                                     OriginalFontAtlas& atlas) {
    if (!module) {
        return false;
    }
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (!resource) {
        return false;
    }
    const DWORD size = SizeofResource(module, resource);
    const auto bytes = static_cast<const std::uint8_t*>(LockResource(LoadResource(module, resource)));
    if (!bytes || size != 8 + static_cast<std::size_t>(width) * height * 4 ||
        atlas_dimension(bytes) != width || atlas_dimension(bytes + 4) != height) {
        return false;
    }
    std::vector<std::uint8_t> rgba(bytes + 8, bytes + size);
    atlas.width = width;
    atlas.height = height;
    atlas.rgba = std::move(rgba);
    return true;
}

inline bool read_embedded_atlas(int id, std::uint32_t width, std::uint32_t height,
                                OriginalFontAtlas& atlas) {
    HMODULE module = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&read_embedded_atlas), &module) &&
        read_embedded_atlas_from(module, id, width, height, atlas)) {
        return true;
    }
    // Test/tool executables that link libdrip_lite can resolve its default
    // atlas resource even though the inline helper is instantiated locally.
    const HMODULE dll = GetModuleHandleW(L"libdrip_lite.dll");
    if (dll && dll != module) {
        return read_embedded_atlas_from(dll, id, width, height, atlas);
    }
    return false;
}

struct FontResources {
    fs::path directory;
    OriginalFontAtlas text;
    OriginalFontAtlas icon;
    OriginalFontAtlas equipment;
    OriginalFontAtlas glint;
};

inline const FontResources& resources() {
    static const FontResources value = [] {
        FontResources result;
        const fs::path directory(environment(L"OPENDRIP_FONT_DIR"));
        if (!directory.empty()) {
            read_atlas(directory / "atlas-0.rgba8", 1148, 1148, result.text);
            read_atlas(directory / "atlas-1.rgba8", 512, 512, result.icon);
            read_atlas(directory / "atlas-2.rgba8", 768, 16, result.equipment);
            read_atlas(directory / "atlas-3.rgba8", 64, 64, result.glint);
            if (result.text.valid() || result.icon.valid() || result.equipment.valid() || result.glint.valid()) {
                result.directory = directory;
            }
        }
        // Captured Drip 3.3 pixel atlases are embedded in libdrip_lite; an
        // explicit directory still overrides any individual sheet.
        if (!result.text.valid()) {
            read_embedded_atlas(101, 1148, 1148, result.text);
        }
        if (!result.icon.valid()) {
            read_embedded_atlas(102, 512, 512, result.icon);
        }
        if (!result.equipment.valid()) {
            read_embedded_atlas(103, 768, 16, result.equipment);
        }
        if (!result.glint.valid()) {
            read_embedded_atlas(104, 64, 64, result.glint);
        }
        return result;
    }();
    return value;
}

}  // namespace original_font_atlas_detail

// Empty when the resource directory is unavailable; callers then keep the
// measured fallback glyphs instead of failing the HUD.
inline const OriginalFontAtlas& original_text_font_atlas() noexcept {
    return original_font_atlas_detail::resources().text;
}

inline const OriginalFontAtlas& original_icon_font_atlas() noexcept {
    return original_font_atlas_detail::resources().icon;
}

inline const OriginalFontAtlas& original_equipment_font_atlas() noexcept {
    return original_font_atlas_detail::resources().equipment;
}

inline const OriginalFontAtlas& original_glint_font_atlas() noexcept {
    return original_font_atlas_detail::resources().glint;
}

inline FontAtlasView hud_font_atlas(const OriginalFontAtlas& external, std::uint32_t side) {
    if (external.width == side && external.height == side && external.valid()) {
        return {side, side, external.rgba.data()};
    }
    return {};
}

// Directory that supplied an external atlas, or an empty string. Diagnostics only.
inline const char* original_font_atlas_directory() noexcept {
    static const std::string value = [] {
        const auto& directory = original_font_atlas_detail::resources().directory;
        const auto utf8 = directory.u8string();
        return std::string(utf8.begin(), utf8.end());
    }();
    return value.c_str();
}

}  // namespace opendrip
