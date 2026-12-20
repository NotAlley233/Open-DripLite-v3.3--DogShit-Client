#include "bed_plates_layout.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <utility>

namespace opendrip {
namespace {

using Vector = std::array<double, 4>;

Vector transform(const std::array<double, 16>& matrix, const Vector& vector) {
    Vector result{};
    for (std::size_t row = 0; row < result.size(); ++row) {
        result[row] = (matrix[row + 12] * vector[3] + matrix[row + 8] * vector[2]) +
                      (matrix[row] * vector[0] + matrix[row + 4] * vector[1]);
    }
    return result;
}

constexpr float distance_size = 9.0f;
constexpr float material_size = 11.0f;
constexpr float unprotected_size = 14.0f;
constexpr float padding = 2.0f;
constexpr std::uint32_t white = 0xffffffffU;

std::string format_distance(double distance) {
    using Format = int (__cdecl*)(char*, std::size_t, std::size_t, const char*, ...);
    static const auto format = []() -> Format {
        const auto runtime = LoadLibraryExW(L"msvcrt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!runtime) {
            return nullptr;
        }
        const auto function = reinterpret_cast<Format>(reinterpret_cast<void*>(GetProcAddress(runtime, "_snprintf_s")));
        if (!function) {
            FreeLibrary(runtime);
        }
        // A resolved function retains the system library for subsequent labels.
        return function;
    }();

    constexpr char pattern[] = "%.0fm";
    char text[32]{};
    // Use the legacy floating-point conversion and discard output that exceeds the native buffer.
    const int length = format ? format(text, sizeof(text), _TRUNCATE, pattern, distance) :
                                 std::snprintf(text, sizeof(text), pattern, distance);
    if (length < 0 || static_cast<std::size_t>(length) >= sizeof(text)) {
        return {};
    }
    return {text, static_cast<std::size_t>(length)};
}

BedLabelLayoutGlyph material_glyph(const BedMaterial& material, float x, float y) {
    constexpr std::array<std::uint8_t, 7> fixed_glyphs{0, 0x30, 0, 0x0f, 0x17, 0x13, 0x20};
    if (material.category < fixed_glyphs.size() && fixed_glyphs[material.category]) {
        return {fixed_glyphs[material.category], x, y, material_size, white};
    }
    return {0x03, x, y, material_size, material.argb};
}

}

std::optional<BedLabelLayout> layout_bed_label(const BedLabel& label, const BedLabelView& view,
                                              const BedLabelLayoutOptions& options,
                                              const BedLabelLayoutMetrics& metrics) {
    const double dx = (label.position[0] + 0.5) - view.position[0];
    const double dy = (label.position[1] + 1.0) - view.position[1];
    const double dz = (label.position[2] + 0.5) - view.position[2];
    const auto clip = transform(view.projection, transform(view.model_view, {dx, dy - view.eye_offset, dz, 1.0}));
    const double depth = (clip[2] / clip[3]) * 0.5 + 0.5;
    if (depth < 0.0 || depth > 1.0) {
        return std::nullopt;
    }
    const float x = static_cast<float>(((clip[0] / clip[3]) * 0.5 + 0.5) * view.width);
    const double projected_y = ((clip[1] / clip[3]) * 0.5 + 0.5) * view.height;
    const float y = static_cast<float>(view.height - projected_y);

    const bool has_materials = !label.materials.empty();
    const float glyph_step = metrics.glyph_width + padding;
    float contents_width = padding;
    if (has_materials) {
        // Category zero gets a fallback glyph but adds no width in the sample.
        for (const auto& material : label.materials) {
            contents_width += material.category ? glyph_step : 0.0f;
        }
    } else {
        // The original measures the background at 11 even though it draws this text at 14.
        contents_width = metrics.text_width(options.unprotected_text, material_size) + padding * 2.0f;
    }

    float distance_width = 0.0f;
    float distance_height = 0.0f;
    float background_width = contents_width;
    std::string distance_text;
    if (options.show_distance) {
        distance_text = format_distance(std::sqrt((dy * dy + dx * dx) + dz * dz));
        distance_width = metrics.text_width(distance_text, distance_size);
        distance_height = metrics.text_line_height + padding;
        background_width = std::max(contents_width, distance_width + padding * 2.0f);
    }
    const float left = (x - background_width * 0.5f) - padding;
    background_width += padding * 2.0f;

    BedLabelLayout layout{};
    layout.background = {
        left, y, background_width, (distance_height + (metrics.glyph_line_height + padding * 2.0f)) + padding * 2.0f,
        5.0f, {0.15f, 0.15f, 0.15f, options.alternate_background ? 0.9f : 0.8f},
        {0.66f, 0.66f, 0.66f, 1.0f}, 0.5f,
    };
    if (options.show_distance) {
        layout.distance = BedLabelLayoutText{std::move(distance_text),
            left + (background_width - distance_width) * 0.5f, y + padding, distance_size, white};
    }

    const float details_y = (distance_height + padding) + y;
    if (has_materials) {
        float glyph_x = padding - contents_width * 0.5f;
        layout.materials.reserve(label.materials.size());
        for (const auto& material : label.materials) {
            layout.materials.push_back(material_glyph(material, glyph_x + x, details_y));
            glyph_x += glyph_step;
        }
    } else {
        const float text_width = metrics.text_width(options.unprotected_text, unprotected_size);
        layout.unprotected = BedLabelLayoutText{std::string(options.unprotected_text),
            left + (background_width - text_width) * 0.5f,
            details_y - (options.show_distance ? 2.0f : 1.0f), unprotected_size, 0xffdd2222U};
    }
    return layout;
}

}
