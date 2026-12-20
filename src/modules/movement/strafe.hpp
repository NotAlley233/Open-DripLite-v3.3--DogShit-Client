#pragma once

#include "../utility/block_in_actions.hpp"

#include <cstdint>
#include <optional>
#include <random>

namespace opendrip {

struct Module36Options {
    float range = 0;
    int32_t interval_ticks = 0;
    int32_t activation_key = 0;
    bool require_held_weapon = false;
    bool require_attack = false;
    bool require_recent_hit = false;
    bool exclude_listed = false;
    bool exclude_teammates = false;
    bool exclude_classified_players = false;
};

struct Module36TargetHit {
    int32_t id;
    int32_t hurt_time;
};

struct Module36Hit {
    int32_t local_hurt_time;
    int32_t local_age;
    int32_t last_attack_age;
    std::optional<Module36TargetHit> target;
};

struct Module36Timing {
    uint64_t delay = 0;
    uint64_t start = 0;
};

struct Module36Host {
    void* context;
    bool interactable;
    bool live_frame;
    uint64_t (*clock_millis)(void*);
    void (*select_target)(void*, float bearing, float range);
    bool (*input_allowed)(void*, const Module36Options&);
    std::optional<Module36Hit> (*hit)(void*);
    int (*movement_mask)(void*, float range);
    void (*set_binding)(void*, Module39Binding, bool pressed, bool suppress_repeat);
    void (*reconcile)(void*, Module39Binding);
};

class Module36 {
public:
    explicit Module36(uint32_t seed = std::mt19937::default_seed) : random_(seed) {}
    void phase_one(const Module36Options& options, const Module36Host& host);
    void deactivate(const Module36Host& host) const;
    Module36Timing timing() const noexcept { return timing_; }

private:
    bool hit_eligible(const std::optional<Module36Hit>& hit) noexcept;
    void rearm(const Module36Options& options, const Module36Host& host);

    std::mt19937 random_;
    Module36Timing timing_;
    uint32_t hit_count_ = 0;
    int32_t previous_hurt_time_ = 0;
    int32_t target_id_ = -1;
};

}
