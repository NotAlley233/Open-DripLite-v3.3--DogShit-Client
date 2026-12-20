#include "render/visual/hud_icon_atlas.hpp"
#include "render/visual/original_font_atlas.hpp"
#include "render/visual/sdf_text_atlas.hpp"
#if defined(OPENDRIP_ATLAS_EMBEDDED_TEST) || defined(OPENDRIP_ATLAS_PARTIAL_TEST)
#include <opendrip/bootstrap.h>
#endif

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

std::vector<std::uint8_t> coverage_from(const opendrip::OriginalFontAtlas& source,
                                        int atlas_x, int atlas_y, int width, int height) {
    std::vector<std::uint8_t> coverage(static_cast<std::size_t>(width) * height);
    for (int y = 0; y < height; ++y) {
        const auto* row = source.rgba.data() +
            (static_cast<std::size_t>(atlas_y + y) * source.width + atlas_x) * 4;
        auto* target = coverage.data() + static_cast<std::size_t>(y) * width;
        for (int x = 0; x < width; ++x) {
            target[x] = row[x * 4 + 3];
        }
    }
    return coverage;
}

bool text_tile_matches() {
    const auto& source = opendrip::original_text_font_atlas();
    if (!source.valid() || source.width != 1148 || source.height != 1148) {
        return false;
    }
    const auto& atlas = opendrip::sdf_text_atlas::make_atlas();
    if (atlas.empty()) {
        return false;
    }
    const auto* glyph = opendrip::sdf_text_atlas::find_glyph('A');
    if (!glyph || glyph->width <= 0 || glyph->height <= 0) {
        return false;
    }
    const auto index = static_cast<std::size_t>(glyph - opendrip::sdf_text_atlas::glyphs);
    const auto origin = opendrip::sdf_text_atlas::glyph_origin(index);
    const auto coverage = coverage_from(source, glyph->atlas_x, glyph->atlas_y, glyph->width, glyph->height);
    const auto distance = opendrip::world_glyph_distance_field(coverage, glyph->width, glyph->height);
    if (distance.size() != coverage.size()) {
        return false;
    }
    for (int y = 0; y < glyph->height; ++y) {
        const auto row = static_cast<std::size_t>(origin[1] + y) * opendrip::sdf_text_atlas::atlas_width + origin[0];
        for (int x = 0; x < glyph->width; ++x) {
            const auto pixel = static_cast<std::size_t>(y) * glyph->width + x;
            const auto& stored = atlas[row + static_cast<std::size_t>(x)];
            if (stored[0] != distance[pixel] || stored[1] != coverage[pixel]) {
                return false;
            }
        }
    }
    return true;
}

bool icon_tile_present() {
    const auto source = opendrip::hud_icon_msdf_source();
    const auto& metric = opendrip::hud_icon_metric(0x3b);
    if (!source || metric.width <= 0 || metric.height <= 0) {
        return false;
    }
    bool inside = false, outside = false;
    for (int y = 0; y < metric.height; ++y) {
        const auto row = static_cast<std::size_t>(metric.atlas_y + y) * source.width;
        for (int x = 0; x < metric.width; ++x) {
            const auto* rgba = source.rgba + 4 * (row + static_cast<std::size_t>(metric.atlas_x + x));
            const bool filled = ((rgba[0] >= 128) + (rgba[1] >= 128) + (rgba[2] >= 128)) >= 2;
            inside |= filled;
            outside |= !filled;
        }
    }
    return inside && outside;
}

bool equipment_tile_present() {
    const auto& source = opendrip::original_equipment_font_atlas();
    if (!source.valid() || source.width != 768 || source.height != 16) {
        return false;
    }
    constexpr int glyph = 0x2a;
    const int x = (glyph - 1) * 16;
    for (int y = 0; y < 16; ++y) {
        for (int column = 0; column < 16; ++column) {
            if (source.rgba[((static_cast<std::size_t>(y) * source.width) + x + column) * 4 + 3] != 0) {
                return true;
            }
        }
    }
    return false;
}

bool glint_tile_present() {
    const auto& source = opendrip::original_glint_font_atlas();
    if (!source.valid() || source.width != 64 || source.height != 64) {
        return false;
    }
    bool any = false;
    for (std::size_t index = 0; index < source.rgba.size(); index += 4) {
        any |= source.rgba[index] != 0 || source.rgba[index + 1] != 0 ||
               source.rgba[index + 2] != 0 || source.rgba[index + 3] != 0;
    }
    return any;
}

#if defined(OPENDRIP_ATLAS_EMBEDDED_TEST) || defined(OPENDRIP_ATLAS_PARTIAL_TEST)
bool embedded_atlas_matches(const opendrip::OriginalFontAtlas& actual, int id, std::uint32_t width,
                            std::uint32_t height) {
    const HMODULE dll = GetModuleHandleW(L"libdrip_lite.dll");
    opendrip::OriginalFontAtlas expected;
    if (!opendrip::original_font_atlas_detail::read_embedded_atlas_from(dll, id, width, height, expected)) {
        return false;
    }
    return actual.width == expected.width && actual.height == expected.height &&
           actual.rgba == expected.rgba;
}
#endif

#ifdef OPENDRIP_ATLAS_PARTIAL_TEST
bool write_partial_icon_override(const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    const std::wstring temp = directory.wstring();
    std::fstream stream(directory / L"atlas-1.rgba8", std::ios::binary | std::ios::out | std::ios::trunc);
    if (!stream) {
        return false;
    }
    constexpr std::uint32_t width = 512, height = 512;
    const std::uint8_t header[8]{
        static_cast<std::uint8_t>(width), static_cast<std::uint8_t>(width >> 8),
        static_cast<std::uint8_t>(width >> 16), static_cast<std::uint8_t>(width >> 24),
        static_cast<std::uint8_t>(height), static_cast<std::uint8_t>(height >> 8),
        static_cast<std::uint8_t>(height >> 16), static_cast<std::uint8_t>(height >> 24),
    };
    stream.write(reinterpret_cast<const char*>(header), sizeof(header));
    std::vector<std::uint8_t> row(static_cast<std::size_t>(width) * 4);
    for (std::uint32_t x = 0; x < width; ++x) {
        const bool white = (x & 1u) == 0;
        row[x * 4 + 0] = white ? 255 : 0;
        row[x * 4 + 1] = white ? 255 : 0;
        row[x * 4 + 2] = white ? 255 : 0;
        row[x * 4 + 3] = 255;
    }
    for (std::uint32_t y = 0; y < height; ++y) {
        // Swap parity on odd rows so the synthetic atlas has both filled and unfilled metric pixels.
        if ((y & 1u) != 0) {
            for (std::uint32_t x = 0; x < width; ++x) {
                row[x * 4 + 0] = row[x * 4 + 0] ? 0 : 255;
                row[x * 4 + 1] = row[x * 4 + 1] ? 0 : 255;
                row[x * 4 + 2] = row[x * 4 + 2] ? 0 : 255;
            }
        }
        stream.write(reinterpret_cast<const char*>(row.data()), static_cast<std::streamsize>(row.size()));
    }
    (void)temp;
    return static_cast<bool>(stream);
}
#endif

bool equipment_chain_gray_present() {
    const auto& source = opendrip::original_equipment_font_atlas();
    if (!source.valid() || source.width != 768 || source.height != 16) {
        return false;
    }
    constexpr int glyph = 0x1b;
    const int x = (glyph - 1) * 16;
    for (int y = 0; y < 16; ++y) {
        for (int column = 0; column < 16; ++column) {
            const auto* pixel = source.rgba.data() +
                (static_cast<std::size_t>(y) * source.width + x + column) * 4;
            if (pixel[3] != 0 &&
                ((pixel[0] == 0xed && pixel[1] == 0xed && pixel[2] == 0xed) ||
                 (pixel[0] == 0xb6 && pixel[1] == 0xb6 && pixel[2] == 0xb6))) {
                return true;
            }
        }
    }
    return false;
}

}  // namespace

int main() {
#if defined(OPENDRIP_ATLAS_EMBEDDED_TEST) || defined(OPENDRIP_ATLAS_PARTIAL_TEST)
    OpenDripBootstrapStatusV1 status{};
    status.size = sizeof(status);
    (void)opendrip_bootstrap_get_status(&status);
#endif
#ifdef OPENDRIP_ATLAS_PARTIAL_TEST
    wchar_t temp_buffer[MAX_PATH]{};
    const DWORD temp_length = GetTempPathW(MAX_PATH, temp_buffer);
    if (temp_length == 0 || temp_length >= MAX_PATH) {
        std::printf("could not locate a temporary directory\n");
        return 1;
    }
    const std::filesystem::path override_dir =
        std::filesystem::path(temp_buffer) / (L"opendrip-atlas-partial-" + std::to_wstring(GetCurrentProcessId()));
    if (!write_partial_icon_override(override_dir) ||
        !SetEnvironmentVariableW(L"OPENDRIP_FONT_DIR", override_dir.c_str())) {
        std::printf("could not prepare the partial atlas override fixture\n");
        return 1;
    }
#endif
    const auto& text = opendrip::original_text_font_atlas();
    const auto& icons = opendrip::original_icon_font_atlas();
    const auto& equipment = opendrip::original_equipment_font_atlas();
    const auto& glint = opendrip::original_glint_font_atlas();
    std::printf("font directory: %s\n", opendrip::original_font_atlas_directory());
    std::printf("text atlas: %ux%u, icon atlas: %ux%u, equipment atlas: %ux%u, glint atlas: %ux%u\n",
                text.width, text.height, icons.width, icons.height, equipment.width, equipment.height,
                glint.width, glint.height);
    if (!text.valid() || !icons.valid() || !glint_tile_present() || !equipment_tile_present() ||
        !equipment_chain_gray_present()) {
        std::printf("original font atlas unavailable\n");
        return 1;
    }
#ifdef OPENDRIP_ATLAS_EMBEDDED_TEST
    if (*opendrip::original_font_atlas_directory() != '\0') {
        std::printf("embedded default test unexpectedly used the external font directory\n");
        return 1;
    }
    if (!embedded_atlas_matches(text, 101, 1148, 1148) || !embedded_atlas_matches(icons, 102, 512, 512) ||
        !embedded_atlas_matches(equipment, 103, 768, 16) || !embedded_atlas_matches(glint, 104, 64, 64)) {
        std::printf("embedded default test did not load all four embedded atlas resources\n");
        return 1;
    }
#endif
#ifdef OPENDRIP_ATLAS_PARTIAL_TEST
    if (*opendrip::original_font_atlas_directory() == '\0') {
        std::printf("partial override test did not report the external atlas directory\n");
        std::filesystem::remove_all(override_dir);
        return 1;
    }
    if (icons.width != 512 || icons.height != 512 || icons.rgba.size() < 8 ||
        icons.rgba[0] != 255 || icons.rgba[1] != 255 || icons.rgba[2] != 255 || icons.rgba[4] != 0) {
        std::printf("partial override test did not load the synthetic icon atlas\n");
        std::filesystem::remove_all(override_dir);
        return 1;
    }
    if (!embedded_atlas_matches(text, 101, 1148, 1148) || embedded_atlas_matches(icons, 102, 512, 512) ||
        !embedded_atlas_matches(equipment, 103, 768, 16) || !embedded_atlas_matches(glint, 104, 64, 64)) {
        std::printf("single-sheet override did not fall back to the embedded resources individually\n");
        std::filesystem::remove_all(override_dir);
        return 1;
    }
    std::filesystem::remove_all(override_dir);
#endif
    if (!text_tile_matches()) {
        std::printf("text SDF tile does not match the original atlas pixels\n");
        return 1;
    }
    if (!icon_tile_present()) {
        std::printf("HUD icon slot 0x3b has no RGB distance contour\n");
        return 1;
    }
    std::printf("world text SDF matches the alpha source; HUD icon 0x3b has an RGB distance contour; equipment cells and glint atlas are present\n");
    return 0;
}
