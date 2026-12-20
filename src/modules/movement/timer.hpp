#pragma once

#include <cstdint>

namespace opendrip {

struct Module37Options {
    int32_t pause_key = 0;
    bool require_movement = false;
    bool require_falling = false;
    bool require_hurt = false;
    bool require_position_trail = false;
    float factor = 1.0f;
    int32_t interval_ticks = 0;
};

struct Module37Frame {
    bool player_available = false;
    bool world_available = false;
    bool settings_available = false;
    uint64_t time = 0;
};

enum class Module37Axis { x, y, z };

struct Module37Host {
    void* context = nullptr;
    bool (*key_down)(void*, int32_t key) = nullptr;
    double (*velocity)(void*, Module37Axis axis) = nullptr;
    bool (*on_ground)(void*) = nullptr;
    int32_t (*hurt_time)(void*) = nullptr;
    bool (*position_trail_active)(void*) = nullptr;
    float (*timer_factor)(void*) = nullptr;
    void (*set_timer_factor)(void*, float value) = nullptr;
};

struct Module37State {
    // Constructor 0x47680 writes -1.0f to the saved factor at +0xb0.
    static constexpr float default_saved_factor = -1.0f;

    uint64_t last_alternation = 0;
    float saved_factor = default_saved_factor;
    bool alternate_to_normal = false;
    bool gated = false;
    int32_t pause_poll_remaining = 0;
    bool paused = false;
    uint32_t hud_color = 0;
    uint32_t hud_accent = 0;
};

class Module37 {
public:
    const Module37State& state() const noexcept { return state_; }
    double hud_factor(const Module37Options& options) const noexcept;
    void phase_six(const Module37Options& options, const Module37Frame& frame,
                   const Module37Host& host);
    void phase_three(const Module37Options& options, const Module37Frame& frame,
                     const Module37Host& host);
    void disable(const Module37Host& host);

private:
    void set_hud_active(bool active) noexcept;
    void gate(const Module37Host& host);

    Module37State state_;
};

}
