#pragma once

#include "../utility/block_in_actions.hpp"

#include <cstdint>
#include <optional>
#include <random>

namespace opendrip {

class Module35;

struct Module1Options {
    int32_t mode = 0;
    int32_t delay_millis = 0;
    int32_t duration_millis = 0;
    bool require_held_weapon = false;
};

struct Module1Hit {
    int32_t age;
    int32_t last_attack_age;
    int32_t target_hurt_time;
};

struct Module1Host {
    void* context;
    bool interactable;
    bool (*sprinting)(void*);
    int16_t (*forward_key_state)(void*);
    bool (*held_weapon)(void*);
    std::optional<Module1Hit> (*target)(void*);
    uint64_t (*now_millis)(void*);
    void (*set_binding)(void*, Module39Binding, bool);
    bool (*restore_forward)(void*);
    bool (*sprint_key_down)(void*);
    void (*set_horizontal_collision)(void*);
};

class Module1 {
public:
    explicit Module1(uint32_t seed = std::mt19937::default_seed) : random_(seed) {}
    void phase_one(const Module1Options& options, const Module1Host& host, Module35& sprint);

private:
    enum class State { idle, pending, active };

    bool eligible(const Module1Options& options, const Module1Host& host);
    uint64_t sample_delay(int32_t millis);

    std::mt19937 random_;
    State state_ = State::idle;
    uint64_t trigger_millis_ = 0;
    uint64_t finish_millis_ = 0;
    int32_t last_target_hurt_time_ = -1;
    bool latched_hit_ = false;
};

}
