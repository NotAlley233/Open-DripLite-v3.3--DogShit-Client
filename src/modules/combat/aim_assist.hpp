#pragma once

#include "aim_assist_relative_turn.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <vector>

namespace opendrip {

struct TrackedAssociationTurnOptions {
    std::int32_t point_mode = 0;
    bool adjust_pitch = false;
    float horizontal_speed = 0.0f;
    float vertical_speed = 0.0f;
    float deadzone_degrees = 0.0f;
};

struct TrackedAssociationTurnSample {
    std::array<double, 3> origin;
    std::array<double, 3> target;
    float yaw;
    float pitch;
};

struct TrackedAssociationOptions {
    std::int32_t target_mode = 0;
    bool require_attack = false;
    bool require_held_item = false;
    bool allow_axe = false;
    bool pause_on_block_hit = false;
    bool retain_until_attack_release = false;
    bool allow_invisible = false;
    bool minimum_range = false;
    bool require_line_of_sight = false;
    float range = 0.f;
    float angular_limit = 0.f;
    float retention_millis = 0.f;
    bool extended_reach = false;
    float reach = 0.f;
    bool exclude_teammates = false;
    bool exclude_listed = false;
    bool exclude_classified_players = false;
    std::optional<TrackedAssociationTurnOptions> turn;
};

struct TrackedAssociationCandidate {
    std::int32_t id = -1;
    std::array<double, 3> position{};
    float eye_height = 0.f;
    float health = 20.f;
    bool local_player = false;
    bool local_vehicle = false;
    bool player = false;
    bool dead = false;
    bool invisible = false;
    bool invisible_to_player = false;
    bool teammate = false;
    bool listed = false;
    bool classified_player = false;
    bool line_of_sight = false;
};

struct TrackedAssociationFrame {
    std::vector<TrackedAssociationCandidate> players;
    std::vector<TrackedAssociationCandidate> living;
    std::array<double, 3> player_position{};
    float eye_height = 0.f;
    float yaw = 0.f;
    float pitch = 0.f;
    std::int32_t player_age = 0;
    std::uint64_t millis = 0;
    std::uint64_t last_other_attack_millis = 0;
    bool interaction_allowed = false;
    bool player_available = false;
    bool world_available = false;
    bool settings_available = false;
    bool attack_down = false;
    bool other_attack_enabled = false;
    bool held_item_passes = false;
    bool block_hit = false;
    std::optional<float> turn_sensitivity;

    bool attack_active() const noexcept {
        return attack_down || (other_attack_enabled && millis - last_other_attack_millis <= 200);
    }
};

struct TrackedAssociationPose {
    std::array<double, 3> position{};
    float eye_height = 0.0f;
};

enum class AssociationCandidateResult { missing, excluded, dead, outside_limits, obscured, accepted };

struct TrackedAssociationPhase6Inputs {
    std::function<std::optional<std::int32_t>()> player_age;
    std::function<bool()> attack_active;
    std::function<std::optional<bool>()> held_item_passes;
    std::function<std::optional<bool>()> block_hit;
    std::function<std::optional<AssociationCandidateResult>(std::int32_t)> retained_target;
    std::function<std::optional<float>()> turn_sensitivity;
    std::function<bool(std::optional<std::int32_t>&)> select_target;
};

std::array<double, 3> association_eye_delta(const TrackedAssociationPose& local,
                                           const TrackedAssociationPose& target) noexcept;
bool association_in_range(const TrackedAssociationOptions& options, const std::array<double, 3>& delta) noexcept;
bool association_in_angle(const TrackedAssociationOptions& options, const std::array<double, 3>& delta,
                          float yaw, float pitch) noexcept;
double association_rank(const std::array<double, 3>& delta) noexcept;

class TrackedAssociation {
public:
    std::optional<std::int32_t> phase4_candidate_id(const TrackedAssociationOptions& options,
                                                   const TrackedAssociationFrame& frame) const noexcept;
    void clear_phase4() noexcept;
    std::optional<std::int32_t> phase4(const TrackedAssociationOptions& options,
                                      const TrackedAssociationFrame& frame) noexcept;
    void phase6(const TrackedAssociationOptions& options, const TrackedAssociationFrame& frame);
    void phase6(const TrackedAssociationOptions& options, const TrackedAssociationFrame& frame,
                const TrackedAssociationPhase6Inputs& inputs);
    void seed_turn(std::uint32_t perturbation, std::uint32_t horizontal, std::uint32_t vertical) noexcept;
    void clear_turn() noexcept;
    std::array<float, 2> turn(const TrackedAssociationTurnOptions& options,
                              const std::optional<TrackedAssociationTurnSample>& sample,
                              double frame_seconds, bool modern) noexcept;
    void deactivate() noexcept;
    std::int32_t published_id() const noexcept;

private:
    void clear_publication() noexcept;
    void clear_target() noexcept;
    void accumulate_turn(const TrackedAssociationTurnOptions& options, const TrackedAssociationTurnSample& sample,
                         double frame_seconds, bool modern) noexcept;
    double turn_unit() noexcept;

    std::int32_t published_id_ = -1;
    std::int32_t retained_id_ = 0;
    std::int32_t last_player_age_ = 0;
    std::uint32_t missed_frames_ = 0;
    std::uint64_t frames_without_attack_ = 0;
    bool had_attack_ = false;
    bool has_attack_ = false;
    bool retains_target_ = false;
    bool target_failed_ = false;
    bool target_dead_ = false;
    bool blocked_ = false;
    std::array<double, 2> pending_turn_{};
    std::array<float, 2> last_turn_speeds_{};
    TurnInterpolation yaw_speed_{4.0f, 5.0f};
    TurnInterpolation pitch_speed_{1.0f, 3.0f};
    std::mt19937 turn_random_;
    std::uint32_t turn_countdown_ = 10;
    float turn_step_ = 0.0f;
    float perturbation_sign_ = 1.0f;
};

}
