#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <random>

namespace opendrip {

struct Module26Options {
    std::array<int32_t, 6> action_keys{};
    int32_t repeat_delay = 0;
    int32_t health_threshold = 0;
};

struct Module26Frame {
    bool player_available = false;
    bool world_available = false;
    bool settings_available = false;
    bool interactable = false;
    int32_t version = 0;
    uint64_t now = 0;
};

struct Module26Host {
    void* context = nullptr;
    bool (*inventory_available)(void*) = nullptr;
    std::optional<float> (*health)(void*) = nullptr;
    int32_t (*find_slot)(void*, int32_t action) = nullptr;
    std::optional<int32_t> (*selected_slot)(void*) = nullptr;
    void (*select_slot)(void*, int32_t slot) = nullptr;
    void (*schedule_right)(void*, bool pressed, uint64_t delay_millis) = nullptr;
    void (*schedule_slot)(void*, int32_t slot, uint64_t delay_millis) = nullptr;
    bool (*post_right)(void*, bool pressed) = nullptr;
};

struct Module26State {
    int32_t action = 0;
    int32_t last_slot = -1;
    int32_t saved_slot = -1;
    uint64_t cooldown_until = 0;
    bool switched_for_health = false;
    uint32_t field_a9c = 0;
    bool field_aa0 = false;
    bool right_held = false;
};

bool module26_matches_item(int32_t version, int32_t action, int32_t id) noexcept;

class Module26 {
public:
    explicit Module26(uint32_t seed = std::mt19937::default_seed) noexcept;

    const Module26State& state() const noexcept { return state_; }
    bool key(const Module26Options& options, int32_t key, bool was_down, bool pressed) noexcept;
    void phase_one(const Module26Options& options, const Module26Frame& frame, const Module26Host& host);
    void reset(const Module26Host& host);
    void set_right_held(const Module26Host& host, bool pressed);

private:
    double random_unit() noexcept;
    uint64_t sample_delay(uint64_t width, uint64_t minimum, uint64_t maximum) noexcept;
    int32_t sample_repeat_delay(int32_t setting) noexcept;

    Module26State state_;
    std::mt19937 random_;
};

}
