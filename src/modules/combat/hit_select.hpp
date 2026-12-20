#pragma once

#include <cstdint>
#include <optional>

namespace opendrip {

struct Module44Options {
    int32_t hurt_threshold = 0;
    bool animate_swing = false;
};

struct Module44Target {
    int32_t id;
    int32_t hurt_time;
};

struct Module44Frame {
    bool interactable = false;
    int32_t local_hurt_time = 0;
    int32_t local_age = 0;
    int32_t last_attack_age = 0;
    std::optional<Module44Target> nearest;
};

struct Module44Crosshair {
    bool matches_nearest = false;
    std::optional<int32_t> hurt_override;
};

struct Module44Host {
    void* context = nullptr;
    Module44Crosshair (*crosshair)(void*) = nullptr;
    void (*swing)(void*) = nullptr;
};

struct Module44State {
    bool blocked = false;
    bool release_consumed = false;
    uint32_t zero_hurt_frames = 0;
    bool zero_hurt_match = false;
    bool saw_unblocked_event = false;
    uint32_t event_frames = 0;
    bool local_hurt_latched = false;
    bool swing_requested = false;
    int32_t tracked_id = -1;
    int32_t tracked_hurt = 0;
    uint32_t hit_count = 0;
};

class Module44 {
public:
    void phase_one(const Module44Options& options, const Module44Frame& frame, const Module44Host& host);
    bool key(int32_t virtual_key, bool pressed) noexcept;
    void deactivate() noexcept;
    const Module44State& state() const noexcept { return state_; }

private:
    void track_hits(const Module44Frame& frame) noexcept;
    void clear_zero_hurt_window() noexcept;
    void clear_phase_input() noexcept;

    Module44State state_;
};

}
