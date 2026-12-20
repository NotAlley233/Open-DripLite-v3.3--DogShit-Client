#pragma once

#include <opendrip/hud.h>

#include <array>
#include <cstddef>
#include <string_view>

namespace opendrip {

struct FpsRow {
    OpenDripHudRow mask;
    float text_x;
    float text_y;
};

inline constexpr float fps_text_size = 9.0f;

class HudFps {
public:
    // Constructor 0x44330 writes 60 to the FPS history slot at +0xd0.
    static constexpr std::size_t history_size = 60;

    void reset(uint64_t now_ns);
    float sample(uint64_t now_ns);
    bool has_sample() const { return count_ != 0; }
    void rebuild_row(uint64_t frame_ms, bool visible, bool lowercase = false);
    std::string_view row_label() const;
    static FpsRow row(float advance, float text_width, float line_height, bool rounded);

private:
    std::array<float, history_size> intervals_{};
    size_t count_ = 0;
    size_t next_ = 0;
    uint64_t previous_ns_ = 0;
    uint64_t label_ms_ = 0;
    float fps_ = 0;
    std::array<char, 16> label_{};
    bool row_visible_ = false;
};

}
