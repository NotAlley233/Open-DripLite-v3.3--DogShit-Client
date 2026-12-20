#pragma once

#include "../shared/native_write_delay.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace opendrip {

using PositionTrailPoint = std::array<double, 3>;

struct PositionTrailCaptureSettings {
    std::int32_t activation_key = 0;
    std::int32_t mode = 0;
    std::int32_t event_limit = 400;
    bool show_trail = false;
    bool require_weapon = false;
    bool alternate_sampling = false;
    bool cancel_on_recent_attack = false;
    bool cancel_on_damage = false;
    bool check_damage_while_inactive = false;
    // Fixture-only override: mode 3 treats the nearby-player probe as true.
    bool test_nearby_override = false;
};

using PositionTrailPositionReader = std::function<std::optional<PositionTrailPoint>()>;

enum class PositionTrailCounter { player_age, last_attacker_age, hurt_time };

struct PositionTrailCaptureFrame {
    bool ready = false;
    PositionTrailPositionReader position;
    std::function<std::optional<bool>()> holds_weapon;
    std::function<std::optional<std::int32_t>(PositionTrailCounter)> counter;
};

bool is_within_position_trail_range(const PositionTrailPoint& player, const PositionTrailPoint& candidate) noexcept;

class PositionTrailCapture {
public:
    void handle_key(const PositionTrailCaptureSettings& settings, std::int32_t key, bool was_down,
                    bool pressed) noexcept;
    void stage6(const PositionTrailCaptureSettings& settings, const PositionTrailCaptureFrame& frame,
                const std::function<std::int64_t()>& unix_microseconds,
                const std::function<double()>& alternate_random,
                const std::function<std::optional<bool>()>& has_nearby_player);
    void reset() noexcept;
    // Fixture-only activation so the module-level hold route can be exercised
    // without a foreground game window or a live nearby-player scene.
    void activate_for_test(const PositionTrailPoint& point) noexcept;
    NativeWriteMode query_delay(bool allowed, bool alternate, std::int32_t configured_delay,
                                std::int32_t& milliseconds) noexcept;
    bool query_read(const PositionTrailCaptureSettings& settings, bool allowed, bool hold_reads) const noexcept;

    bool active() const noexcept { return active_; }
    const PositionTrailPoint& anchor() const noexcept { return anchor_; }
    const std::vector<PositionTrailPoint>& samples() const noexcept { return samples_; }

private:
    void clear_path() noexcept;
    void stop() noexcept;
    bool seed(const PositionTrailPositionReader& read_position,
              const std::function<std::int64_t()>& unix_microseconds);

    PositionTrailPoint anchor_{};
    std::vector<PositionTrailPoint> samples_;
    std::uint64_t last_sample_ms_ = 0;
    std::uint64_t event_count_ = 0;
    std::int32_t stage_skip_ = 0;
    std::int32_t release_countdown_ = 0;
    std::int32_t alternate_length_ = 0;
    std::int32_t previous_hurt_time_ = 0;
    std::int32_t hurt_increases_ = 0;
    bool weapon_latched_ = false;
    bool alternate_phase_ = false;
    bool active_ = false;
    bool held_ = false;
    bool toggled_ = false;
};

struct PositionTrailSettings {
    bool active;
    bool show_trail;
    std::int32_t effect_mode;
    std::array<float, 3> rgb;
};

struct PositionTrailView {
    bool frame_ready;
    std::int32_t version_selection;
    PositionTrailPoint origin;
    float player_height;
};

struct PositionTrailLayout {
    std::array<float, 4> color{};
    std::vector<std::array<double, 16>> boxes;
    bool composite_outline = false;
};

PositionTrailLayout layout_position_trail(const PositionTrailSettings& settings, const PositionTrailView& view,
                                          const PositionTrailPoint& anchor,
                                          const std::vector<PositionTrailPoint>& samples);

}
