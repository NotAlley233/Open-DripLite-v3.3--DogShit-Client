#pragma once

#include <cstdint>

namespace opendrip {

struct Module34Options {
    bool blocks_only = false;
    bool wool_only = false;
    bool throwables_only = false;
    bool shift_inventory = false;
    bool pause_while_left = false;
    int32_t startup_delay_ms = 0;
    float rate = 0.0f;
};

struct Module34Frame {
    bool has_local_player = false;
    bool has_world = false;
    bool has_settings = false;
    bool interactable = false;
    bool player_inventory = false;
    bool hotbar_full = false;
    bool left_down = false;
    bool right_down = false;
    bool shift_down = false;
    bool has_selected_stack = false;
    bool throwable = false;
    bool wool = false;
    bool block = false;
    int32_t remaining_use_ticks = 0;
};

struct Module34Sources {
    void* context = nullptr;
    uint64_t (*millis)(void*) = nullptr;
    double (*unit)(void*) = nullptr;
    double (*rate_mix)(void*, bool pressed) = nullptr;
    double (*hold_fraction)(void*) = nullptr;
    void (*post_right)(void*, bool pressed) = nullptr;
};

struct Module34State {
    uint64_t delay = 0;
    uint64_t start = 0;
    float hold_fraction = 0.0f;
    float rate = 0.0f;
    bool physical_down = false;
    bool effective_down = false;
    bool restored = true;
    bool interactable = false;
    bool waiting_for_start = false;
};

class Module34 {
public:
    void phase_five(const Module34Options& options, const Module34Frame& frame, const Module34Sources& sources);
    void deactivate(bool physical_right, const Module34Sources& sources);

    const Module34State& state() const noexcept { return state_; }

private:
    void restore(bool physical_right, const Module34Sources& sources);
    void schedule(float rate, const Module34Sources& sources);

    Module34State state_;
};

}
