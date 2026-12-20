#pragma once

#include "auto_clicker_cadence.hpp"
#include "auto_clicker_phase_one.hpp"

#include <cstdint>
#include <optional>

namespace opendrip {

struct Module7Options {
    Module7CadenceOptions cadence;
    bool weapon_only = false;
    bool hold_to_mine = false;
    bool shift_container_click = false;
    bool fast_container_click = false;
    bool wait_for_fall = false;
    int32_t right_mode = 0;
    bool require_right_down = false;
    float left_rate = 0.0f;
    float right_rate = 0.0f;
    bool extended_reach = false;
    float reach = 0.0f;
};

struct Module7PhaseFiveFrame {
    bool has_local_player = false;
    bool has_world = false;
    bool has_settings = false;
    bool interactable = false;
    bool container_open = false;
    bool left_down = false;
    bool right_down = false;
    bool shift_down = false;
    bool container_shift_down = false;
};

enum class Module7HeldItem { empty, other, weapon, strict_weapon };

struct Module7Target {
    int32_t id;
    int32_t hurt_time;
    double distance_squared;
};

struct Module7Host {
    void* context = nullptr;
    Module7HeldItem (*held_item)(void*) = nullptr;
    int32_t (*remaining_use_ticks)(void*) = nullptr;
    bool (*mining)(void*) = nullptr;
    bool (*block_hit)(void*) = nullptr;
    std::optional<Module7Target> (*nearest_target)(void*) = nullptr;
    std::optional<int32_t> (*container_slot)(void*) = nullptr;
    int32_t (*right_button_filter)(void*) = nullptr;
    void (*post_button)(void*, Module7Button, bool pressed) = nullptr;
};

struct Module7Sources {
    Module7CadenceSources cadence{};
};

struct Module7ButtonState {
    bool physical_down = false;
    bool effective_down = false;
    bool restored = false;
};

struct Module7State {
    Module7ButtonState left;
    Module7ButtonState right;
    bool initialized = false;
    bool container_open = false;
    bool interactable = false;
    bool mining = false;
    bool nearby = false;
    bool target_hurt = false;
    int32_t container_slot = -1;
    int32_t right_target_id = -1;
    int32_t right_target_threshold = -1;
    int32_t right_target_hurt_time = -1;
};

class Module7 {
public:
    void phase_one(const Module7PhaseOneFrame& frame) noexcept { phase_one_.update(frame); }
    void phase_five(const Module7Options& options, const Module7PhaseFiveFrame& frame, const Module7Host& host,
                    const Module7Sources& sources);
    void deactivate(const Module7Host& host);

    const Module7State& state() const noexcept { return state_; }
    const Module7PhaseOneState& phase_one_state() const noexcept { return phase_one_.state(); }
    const Module7Cadence& cadence() const noexcept { return cadence_; }

private:
    bool eligible(const Module7Options& options, const Module7PhaseFiveFrame& frame, const Module7Host& host);
    void update_target_flags(const Module7Options& options, const std::optional<Module7Target>& target) noexcept;
    void clear_right_target() noexcept;
    bool right_target_allows(const std::optional<Module7Target>& target, const Module7CadenceSources& sources);
    void handle_left(const Module7Options& options, const Module7PhaseFiveFrame& frame, const Module7Host& host,
                     const Module7CadenceSources& sources);
    void handle_container(const Module7Options& options, const Module7PhaseFiveFrame& frame, const Module7Host& host,
                          const Module7CadenceSources& sources);
    void restore(Module7Button button, const Module7Host& host);
    void restore_both(const Module7Host& host);
    void reschedule(Module7Button button, bool pressed, float rate, const Module7Options& options,
                    const Module7CadenceSources& sources);
    void post_and_reschedule(Module7Button button, bool pressed, const Module7Options& options, const Module7Host& host,
                             const Module7CadenceSources& sources);

    Module7State state_;
    Module7PhaseOne phase_one_;
    Module7Cadence cadence_;
};

}
