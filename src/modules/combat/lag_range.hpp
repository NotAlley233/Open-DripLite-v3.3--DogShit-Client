#pragma once

#include "../shared/native_write_delay.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace opendrip {

enum class WriteDelayMode { idle = 0, ramp = 1, full = 2 };

struct WriteDelayCandidate {
    std::int32_t entity_id = 0;
    std::array<double, 3> position{};
    bool eligible = false;
};

struct WriteDelayFrame {
    bool ready = false;
    bool holds_weapon = false;
    std::array<double, 3> player_position{};
    std::int32_t player_age = 0;
    std::int32_t last_attack_age = 0;
    std::int32_t player_hurt_time = 0;
    std::optional<std::int32_t> attack_target_hurt_time;
    std::int64_t timestamp_millis = 0;
    // Preserve player-list order and retain ineligible entries for ID matching during the ramp.
    std::vector<WriteDelayCandidate> candidates;
};

struct WriteDelaySnapshot {
    WriteDelayMode mode = WriteDelayMode::idle;
    std::int64_t started_millis = 0;
    std::int32_t stage_countdown = 0;
    bool weapon_latched = false;
    std::int32_t release_countdown = 0;
    bool attack_latched = false;
    std::int32_t previous_target_hurt_time = 0;
    std::int32_t target_entity_id = 0;
    float near_distance = 6.0f;
    float far_distance = 12.0f;
    std::uint32_t primary_color = 0;
    std::uint32_t secondary_color = 0;
};

class WriteDelayState {
public:
    void stage2(const WriteDelayFrame& frame, bool require_weapon, const std::function<double()>& draw_random);
    void reset() noexcept;
    // Branches without a delay output preserve the caller's milliseconds value.
    NativeWriteMode query_delay(bool allowed, std::int32_t configured_delay, std::int32_t& milliseconds,
                                const std::function<std::int64_t()>& unix_microseconds);

    const WriteDelaySnapshot& snapshot() const noexcept { return state_; }

private:
    void clear_selection() noexcept;
    void sample_distances(const std::function<double()>& draw_random);
    void release(const std::function<double()>& draw_random);

    WriteDelaySnapshot state_;
};

}
