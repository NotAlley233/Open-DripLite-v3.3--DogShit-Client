#pragma once

#include "../../modules/visual/hud_font_metrics.hpp"
#include "original_font_atlas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace opendrip {
namespace hud_icon_atlas_detail {

struct Point {
    float x, y;
};

inline float length(Point point) {
    return std::sqrt(point.x * point.x + point.y * point.y);
}

inline float stroke(Point sample, Point start, Point end, float radius) {
    const Point offset{sample.x - start.x, sample.y - start.y};
    const Point segment{end.x - start.x, end.y - start.y};
    const float progress = std::clamp((offset.x * segment.x + offset.y * segment.y) /
                                      (segment.x * segment.x + segment.y * segment.y), 0.0f, 1.0f);
    return radius - length({offset.x - progress * segment.x, offset.y - progress * segment.y});
}

inline float box(Point offset, Point half_extent) {
    const float x = std::abs(offset.x) - half_extent.x;
    const float y = std::abs(offset.y) - half_extent.y;
    return -(length({std::max(x, 0.0f), std::max(y, 0.0f)}) + std::min(std::max(x, y), 0.0f));
}

inline float watermark_distance(Point sample, float width, float height) {
    constexpr std::array cap{
        Point{0.28f, 0.16f}, Point{0.68f, 0.16f}, Point{0.80f, 0.24f}, Point{0.86f, 0.32f},
        Point{0.86f, 0.52f}, Point{0.77f, 0.52f}, Point{0.71f, 0.66f}, Point{0.65f, 0.66f},
        Point{0.65f, 0.49f}, Point{0.45f, 0.49f}, Point{0.43f, 0.57f}, Point{0.36f, 0.57f},
        Point{0.36f, 0.45f}, Point{0.28f, 0.45f}, Point{0.24f, 0.36f}, Point{0.18f, 0.36f},
        Point{0.14f, 0.51f}, Point{0.14f, 0.31f}, Point{0.20f, 0.23f},
    };
    const Point normalized{sample.x / width, sample.y / height};
    bool inside = false;
    float edge = -std::max(width, height);
    for (std::size_t i = 0, j = cap.size() - 1; i < cap.size(); j = i++) {
        const auto a = cap[j], b = cap[i];
        if ((a.y > normalized.y) != (b.y > normalized.y) &&
            normalized.x < a.x + (b.x - a.x) * ((normalized.y - a.y) / (b.y - a.y))) {
            inside = !inside;
        }
        edge = std::max(edge, stroke(sample, {a.x * width, a.y * height}, {b.x * width, b.y * height}, 0.0f));
    }
    const Point offset{(normalized.x - 0.5f) / 0.33f, (normalized.y - 0.51f) / 0.37f};
    const float size = std::min(width, height);
    const float rim = std::min((0.12f - std::abs(length(offset) - 1.0f)) * size * 0.33f,
                               sample.y - height * 0.39f);
    return std::max(inside ? -edge : edge, rim);
}

inline float signed_distance(std::uint8_t glyph, Point sample, float width, float height) {
    const float size = std::min(width, height);
    const auto point = [width, height](float x, float y) { return Point{x * width, y * height}; };
    const Point center_offset{sample.x - width * 0.5f, sample.y - height * 0.5f};
    switch (glyph) {
    case 0x21: // Ring
        return size * 0.09f - std::abs(length(center_offset) - size * 0.23f);
    case 0x22: // Zigzag
        return std::max({stroke(sample, point(0.60f, 0.23f), point(0.37f, 0.49f), size * 0.12f),
                         stroke(sample, point(0.37f, 0.49f), point(0.63f, 0.51f), size * 0.12f),
                         stroke(sample, point(0.63f, 0.51f), point(0.40f, 0.77f), size * 0.12f)});
    case 0x27: // Chevron
        return std::max(stroke(sample, point(0.39f, 0.32f), point(0.65f, 0.50f), size * 0.11f),
                        stroke(sample, point(0.65f, 0.50f), point(0.39f, 0.68f), size * 0.11f));
    case 0x2c: { // Diamond
        constexpr float diagonal = 0.70710678f;
        const Point rotated{(center_offset.x + center_offset.y) * diagonal,
                            (center_offset.y - center_offset.x) * diagonal};
        return box(rotated, {size * 0.21f, size * 0.21f});
    }
    case 0x2e: // Checkmark
        return std::max(stroke(sample, point(0.27f, 0.54f), point(0.43f, 0.70f), size * 0.11f),
                        stroke(sample, point(0.43f, 0.70f), point(0.73f, 0.30f), size * 0.11f));
    case 0x3a: { // Exclamation mark
        const Point dot = point(0.5f, 0.74f);
        return std::max(stroke(sample, point(0.5f, 0.26f), point(0.5f, 0.48f), size * 0.10f),
                        size * 0.10f - length({sample.x - dot.x, sample.y - dot.y}));
    }
    case 0x3b:
        return watermark_distance(sample, width, height);
    default:
        return -size;
    }
}

}

inline FontAtlasView hud_icon_msdf_source() {
    static const auto source = hud_font_atlas(original_icon_font_atlas(), hud_icon_atlas_size);
    return source;
}

inline std::vector<std::uint8_t> make_hud_icon_atlas() {
    constexpr auto side = static_cast<std::size_t>(hud_icon_atlas_size);
    std::vector<std::uint8_t> atlas(side * side);
    // Without the recovered pixels, keep the locally drawn contours at the
    // metric cell positions.
    constexpr float distance_range = 26.0f;
    for (unsigned glyph = 0; glyph < 256; ++glyph) {
        const auto& metric = hud_icon_metric(static_cast<std::uint8_t>(glyph));
        const float width = static_cast<float>(metric.width);
        const float height = static_cast<float>(metric.height);
        for (int y = 0; y < metric.height; ++y) {
            const auto row = static_cast<std::size_t>(metric.atlas_y + y) * side;
            for (int x = 0; x < metric.width; ++x) {
                const hud_icon_atlas_detail::Point sample{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f};
                const float distance = hud_icon_atlas_detail::signed_distance(metric.glyph, sample, width, height);
                const float value = std::clamp(0.5f + distance / distance_range, 0.0f, 1.0f);
                atlas[row + static_cast<std::size_t>(metric.atlas_x + x)] =
                    static_cast<std::uint8_t>(value * 255.0f + 0.5f);
            }
        }
    }
    return atlas;
}

}
