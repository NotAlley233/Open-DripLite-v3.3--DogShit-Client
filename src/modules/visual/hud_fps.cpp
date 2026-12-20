#include "hud_fps.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>

namespace opendrip {

void HudFps::reset(uint64_t now_ns) {
    count_ = next_ = 0;
    previous_ns_ = now_ns;
    label_ms_ = 0;
    fps_ = 0;
    label_[0] = '\0';
    row_visible_ = false;
}

float HudFps::sample(uint64_t now_ns) {
    const uint64_t elapsed_bits = now_ns - previous_ns_;
    int64_t elapsed;
    std::memcpy(&elapsed, &elapsed_bits, sizeof(elapsed));
    intervals_[next_] = static_cast<float>(elapsed) / 1'000'000'000.0f;
    previous_ns_ = now_ns;
    next_ = (next_ + 1) % intervals_.size();
    count_ = std::min(count_ + 1, intervals_.size());

    const size_t first = count_ == intervals_.size() ? next_ : 0;
    float sum = 0;
    for (size_t offset = 0; offset < count_; ++offset) {
        sum += intervals_[(first + offset) % intervals_.size()];
    }
    fps_ = 1.0f / (sum / static_cast<float>(count_));
    return fps_;
}

void HudFps::rebuild_row(uint64_t frame_ms, bool visible, bool lowercase) {
    row_visible_ = visible;
    if (visible && (label_ms_ == 0 || frame_ms - label_ms_ >= 751)) {
        const int32_t number = fps_ >= -2147483648.0f && fps_ < 2147483648.0f
            ? static_cast<int32_t>(fps_) : std::numeric_limits<int32_t>::min();
        // The two captured format resources select on the shared lowercase flag.
        constexpr char uppercase_suffix[] = " FPS";
        constexpr char lowercase_suffix[] = " fps";
        const char* const suffix = lowercase ? lowercase_suffix : uppercase_suffix;
        const std::size_t suffix_size = lowercase ? sizeof(lowercase_suffix) : sizeof(uppercase_suffix);
        char* const start = label_.data();
        char* const end = std::to_chars(start, start + label_.size() - suffix_size, number).ptr;
        std::memcpy(end, suffix, suffix_size);
        label_ms_ = frame_ms;
    }
}

std::string_view HudFps::row_label() const {
    return row_visible_ ? std::string_view(label_.data()) : std::string_view{};
}

FpsRow HudFps::row(float advance, float text_width, float line_height, bool rounded) {
    advance += 5.0f;
    if (!rounded) {
        advance += 5.0f;
    }
    // The source operand of MAXSS wins on unordered values.
    float width = (20.0f > text_width ? 20.0f : text_width) + 5.0f;
    float height = line_height;
    if (rounded) {
        width += 5.0f;
        height += 5.0f;
    }
    return {{advance, 5.0f, width, height, height / 3.0f, 1, 0, 0},
            (width - text_width) * 0.5f, (height - line_height) * 0.5f};
}

}
