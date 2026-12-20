#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <random>

namespace opendrip {

struct Module13Options {
    int32_t mode = 0;
    bool require_physical_sneak = false;
    bool require_on_ground = false;
    int32_t release_delay = 0;
    float edge_distance = 0.0f;
};

struct Module13Frame {
    bool player_available = false;
    bool world_available = false;
    bool settings_available = false;
    bool input_available = false;
    bool on_ground = false;
    float pitch = 0.0f;
};

enum class Module13MainHand {
    Other,
    Block,
    SuppressOffhand,
};

struct Module13Geometry {
    bool sneaking = false;
    float movement_speed = 0.0f;
    float yaw = 0.0f;
    std::array<double, 3> position{};
    float velocity_x = 0.0f;
    float velocity_z = 0.0f;
    double bounds_min_y = 0.0;
};

struct Module13Host {
    void* context = nullptr;
    std::optional<bool> (*physical_sneak)(void*) = nullptr;
    bool (*set_sneak)(void*, bool pressed) = nullptr;
    bool (*binding_pressed)(void*, int32_t slot) = nullptr;
    Module13MainHand (*main_hand)(void*) = nullptr;
    bool (*offhand_block)(void*) = nullptr;
    bool (*geometry)(void*, bool needs_movement_speed, Module13Geometry&) = nullptr;
    std::optional<bool> (*block_is_air)(void*, int32_t x, int32_t y, int32_t z) = nullptr;
};

struct Module13State {
    // Constructor 0x427d0 writes 0x3e7 to the input counter at +0xab8.
    static constexpr int32_t initial_input_counter = 999;

    bool holding_block = false;
    bool auto_sneak = false;
    bool key_down = false;
    bool physical_down = false;
    bool binding_down = false;
    int32_t input_counter = initial_input_counter;
    int32_t release_ticks = 0;
    float edge_distance = 0.0f;
};

class Module13 {
public:
    explicit Module13(uint32_t seed = std::mt19937::default_seed) noexcept;

    const Module13State& state() const noexcept { return state_; }
    void phase_one(const Module13Options& options, const Module13Frame& frame, const Module13Host& host);
    void reset(const Module13Frame& frame, const Module13Host& host);
    void deactivate(const Module13Frame& frame, const Module13Host& host);
    void window_press_released() noexcept;

private:
    bool gate(const Module13Options& options, const Module13Frame& frame, const Module13Host& host);
    void set_sneak(const Module13Frame& frame, const Module13Host& host, bool pressed);
    void update_edge(const Module13Options& options, const Module13Frame& frame, const Module13Host& host);
    float sample_edge_distance(const Module13Options& options) noexcept;
    int32_t sample_release_ticks(int32_t delay) noexcept;
    double random_unit() noexcept;

    Module13State state_;
    std::mt19937 random_;
};

}
