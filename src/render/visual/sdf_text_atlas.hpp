#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "world_glyph_batch.hpp"
#include "world_glyph_distance.hpp"
#include "original_font_atlas.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <vector>

namespace opendrip::sdf_text_atlas {

// Atlas rectangle and bearings from the regular typeface's measured records.
struct Glyph {
    std::uint8_t symbol;
    int atlas_x, atlas_y;
    int width, height, x_offset, y_offset;
};

inline constexpr Glyph glyphs[]{
#include "../world_font_glyphs.inc"
};

inline constexpr int font_padding = 13;
inline constexpr int tile_gutter = 8;
inline constexpr int tile_width = 168;
inline constexpr int tile_height = 200;
inline constexpr int atlas_columns = 10;
inline constexpr int atlas_width = atlas_columns * tile_width;
inline constexpr int atlas_height = static_cast<int>((std::size(glyphs) + atlas_columns - 1) / atlas_columns) * tile_height;

inline FontAtlasView hud_msdf_source() {
    // The original type 0 metric header supplies a 1148 by 1148 UV grid.
    static const auto source = hud_font_atlas(original_text_font_atlas(), 1148);
    return source;
}

inline std::array<int, 2> glyph_origin(std::size_t index) {
    return {static_cast<int>(index % atlas_columns) * tile_width + tile_gutter,
            static_cast<int>(index / atlas_columns) * tile_height + tile_gutter};
}

inline const Glyph* find_glyph(std::uint8_t symbol) {
    const auto glyph = std::lower_bound(std::begin(glyphs), std::end(glyphs), symbol,
                                       [](const Glyph& candidate, std::uint8_t index) {
                                           return candidate.symbol < index;
                                       });
    return glyph != std::end(glyphs) && glyph->symbol == symbol ? glyph : nullptr;
}

struct GdiFont {
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT face = CreateFontW(-world_glyph_base_size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                             DEFAULT_PITCH, L"Segoe UI");

    ~GdiFont() {
        if (dc) DeleteDC(dc);
        if (face) DeleteObject(face);
    }
};

using AtlasPixel = std::array<std::uint8_t, 2>;
static_assert(sizeof(AtlasPixel) == 2);

inline bool original_coverage(const Glyph& glyph, const OriginalFontAtlas& source,
                              std::vector<std::uint8_t>& coverage) {
    if (glyph.width <= 0 || glyph.height <= 0 || glyph.atlas_x < 0 || glyph.atlas_y < 0) {
        return false;
    }
    if (static_cast<std::uint32_t>(glyph.atlas_x) + static_cast<std::uint32_t>(glyph.width) > source.width ||
        static_cast<std::uint32_t>(glyph.atlas_y) + static_cast<std::uint32_t>(glyph.height) > source.height) {
        return false;
    }
    coverage.resize(static_cast<std::size_t>(glyph.width) * glyph.height);
    for (int y = 0; y < glyph.height; ++y) {
        const auto* row = source.rgba.data() +
            (static_cast<std::size_t>(glyph.atlas_y + y) * source.width + glyph.atlas_x) * 4;
        auto* target = coverage.data() + static_cast<std::size_t>(y) * glyph.width;
        for (int x = 0; x < glyph.width; ++x) {
            target[x] = row[x * 4 + 3];
        }
    }
    return true;
}

inline bool original_rect_fits(const Glyph& glyph, const OriginalFontAtlas& source) {
    if (glyph.width <= 0 || glyph.height <= 0) {
        return true;
    }
    return glyph.atlas_x >= 0 && glyph.atlas_y >= 0 &&
           static_cast<std::uint32_t>(glyph.atlas_x) + static_cast<std::uint32_t>(glyph.width) <= source.width &&
           static_cast<std::uint32_t>(glyph.atlas_y) + static_cast<std::uint32_t>(glyph.height) <= source.height;
}

inline std::vector<AtlasPixel> build_atlas() {
    const auto& original = original_text_font_atlas();
    bool use_original = original.valid();
    if (use_original) {
        use_original = std::all_of(std::begin(glyphs), std::end(glyphs),
                                   [&](const Glyph& glyph) { return original_rect_fits(glyph, original); });
    }
    std::unique_ptr<GdiFont> font;
    if (!use_original) {
        font = std::make_unique<GdiFont>();
        if (!font->dc || !font->face || !SelectObject(font->dc, font->face)) {
            return {};
        }
    }
    MAT2 identity{};
    identity.eM11.value = identity.eM22.value = 1;
    std::vector<AtlasPixel> atlas(atlas_width * atlas_height);
    for (std::size_t index = 0; index < std::size(glyphs); ++index) {
        const auto& glyph = glyphs[index];
        if (glyph.width == 0 || glyph.height == 0) {
            continue;
        }
        const auto origin = glyph_origin(index);
        std::vector<std::uint8_t> coverage;
        if (use_original) {
            if (!original_coverage(glyph, original, coverage)) {
                return {};
            }
        } else {
            if (glyph.symbol == 0xff) {
                // Without the recovered badge pixels, keep the full SDF range at the cell edges.
                constexpr float distance_range = 26.0f;
                const float center_x = glyph.width * 0.5f;
                const float center_y = glyph.height * 0.5f;
                const float radius = std::min(center_x, center_y) - font_padding - 1.0f;
                for (int y = 0; y < glyph.height; ++y) {
                    auto* row = atlas.data() + (origin[1] + y) * atlas_width + origin[0];
                    const float dy = static_cast<float>(y) + 0.5f - center_y;
                    for (int x = 0; x < glyph.width; ++x) {
                        const float dx = static_cast<float>(x) + 0.5f - center_x;
                        const float distance = radius - std::sqrt(dx * dx + dy * dy);
                        const float sdf = std::clamp(0.5f + distance / distance_range, 0.0f, 1.0f);
                        const float alpha = std::clamp(0.5f + distance, 0.0f, 1.0f);
                        row[x] = {static_cast<std::uint8_t>(sdf * 255.0f + 0.5f),
                                  static_cast<std::uint8_t>(alpha * 255.0f + 0.5f)};
                    }
                }
                continue;
            }
            GLYPHMETRICS metrics{};
            UINT symbol = glyph.symbol;
            auto length = GetGlyphOutlineW(font->dc, symbol, GGO_GRAY8_BITMAP, &metrics, 0, nullptr, &identity);
            if (length == GDI_ERROR || !length) {
                symbol = L'?';
                length = GetGlyphOutlineW(font->dc, symbol, GGO_GRAY8_BITMAP, &metrics, 0, nullptr, &identity);
            }
            if (length == GDI_ERROR || !length || !metrics.gmBlackBoxX || !metrics.gmBlackBoxY) {
                return {};
            }
            std::vector<BYTE> raster(length);
            if (GetGlyphOutlineW(font->dc, symbol, GGO_GRAY8_BITMAP, &metrics,
                                length, raster.data(), &identity) != length) {
                return {};
            }
            const std::size_t pitch = (metrics.gmBlackBoxX + 3u) & ~3u;
            if (pitch > raster.size() / metrics.gmBlackBoxY) {
                return {};
            }
            const int width = glyph.width - 2 * font_padding;
            const int height = glyph.height - 2 * font_padding;
            coverage.assign(static_cast<std::size_t>(glyph.width) * glyph.height, 0);
            for (int y = 0; y < height; ++y) {
                const std::size_t source_y =
                    static_cast<std::size_t>(2 * y + 1) * metrics.gmBlackBoxY / (2 * height);
                auto* row = coverage.data() + (font_padding + y) * glyph.width + font_padding;
                for (int x = 0; x < width; ++x) {
                    const std::size_t source_x =
                        static_cast<std::size_t>(2 * x + 1) * metrics.gmBlackBoxX / (2 * width);
                    row[x] = static_cast<std::uint8_t>(raster[source_y * pitch + source_x] * 255u / 64u);
                }
            }
        }
        const auto distance = world_glyph_distance_field(coverage, glyph.width, glyph.height);
        if (distance.size() != coverage.size()) {
            return {};
        }
        for (int y = 0; y < glyph.height; ++y) {
            auto* row = atlas.data() + (origin[1] + y) * atlas_width + origin[0];
            for (int x = 0; x < glyph.width; ++x) {
                const auto pixel = static_cast<std::size_t>(y) * glyph.width + x;
                row[x] = {distance[pixel], coverage[pixel]};
            }
        }
    }
    return atlas;
}

// The image is decoded once per process; both HUD and world text share it.
inline const std::vector<AtlasPixel>& make_atlas() {
    static const std::vector<AtlasPixel> atlas = build_atlas();
    return atlas;
}

} // namespace opendrip::sdf_text_atlas
