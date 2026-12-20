#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

namespace opendrip {

struct Module38Options {
    int32_t mode = 0;
    bool require_nearby = false;
    bool require_attack = false;
    bool require_sprinting = false;
    bool check_target_hurt = false;
    float chance = 100.0f;
    float horizontal_min = 100.0f;
    float horizontal_max = 100.0f;
    float away_min = 100.0f;
    float away_max = 100.0f;
    int32_t hurt_offset = 0;
};

struct Module38Candidate {
    std::array<double, 3> position{};
    int32_t id = -1;
    int32_t hurt_time = 0;
    float health = 20.0f;
    bool local_player = false;
    bool dead = false;
};

struct Module38Frame {
    bool player_available = false;
    bool world_available = false;
    bool settings_available = false;
    bool input_available = false;
    int32_t version = 0;
    bool left_down = false;
    uint64_t millis = 0;
    std::optional<uint64_t> last_secondary_attack_millis;
    int32_t age = 0;
    int32_t last_attack_age = 0;
    int32_t hurt_time = 0;
    bool sprinting = false;
    bool on_ground = false;
    std::array<double, 3> position{};
    std::array<double, 3> velocity{};
    float yaw = 0.0f;
    std::vector<Module38Candidate> players;
};

struct Module38State {
    bool hurt_latched = false;
    bool jump_pending = false;
    int32_t attack_gap = 2;
    int32_t target_hurt_increases = 0;
    int32_t target_hurt_time = 0;
    int32_t target_id = -1;
};

struct Module38Host {
    void* context = nullptr;
    void (*set_jump)(void*, bool pressed) = nullptr;
    void (*set_horizontal_velocity)(void*, double x, double z) = nullptr;
};

class Module38 {
public:
    explicit Module38(uint32_t seed = std::mt19937::default_seed) noexcept;

    const Module38State& state() const noexcept { return state_; }
    void phase_one(Module38Options& options, const Module38Frame& frame, const Module38Host& host);
    void release_jump(const Module38Frame& frame, const Module38Host& host);

private:
    bool target_hurt_allows(const Module38Frame& frame) noexcept;
    double random_unit() noexcept;

    Module38State state_;
    std::mt19937 random_;
};

}
