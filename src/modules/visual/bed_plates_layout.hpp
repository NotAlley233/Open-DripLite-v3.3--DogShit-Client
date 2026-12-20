#pragma once

#include "bed_plates.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace opendrip {

struct BedLabelView {
    std::array<double, 3> position;
    std::array<double, 16> model_view, projection;
    float eye_offset, width, height;
};

struct BedLabelLayoutOptions {
    bool show_distance, alternate_background;
    std::string_view unprotected_text;
};

struct BedLabelLayoutMetrics {
    float glyph_width, glyph_line_height, text_line_height;
    float (*text_width)(std::string_view, float);
};

struct BedLabelLayoutText {
    std::string text;
    float x, y, size;
    std::uint32_t argb;
};

struct BedLabelLayoutGlyph {
    std::uint8_t glyph;
    float x, y, size;
    std::uint32_t argb;
};

struct BedLabelLayoutBackground {
    float x, y, width, height, radius;
    std::array<float, 4> rgba, outline_rgba;
    float outline_width;
};

struct BedLabelLayout {
    BedLabelLayoutBackground background;
    std::optional<BedLabelLayoutText> distance, unprotected;
    std::vector<BedLabelLayoutGlyph> materials;
};

std::optional<BedLabelLayout> layout_bed_label(const BedLabel& label, const BedLabelView& view,
                                              const BedLabelLayoutOptions& options,
                                              const BedLabelLayoutMetrics& metrics);

}
