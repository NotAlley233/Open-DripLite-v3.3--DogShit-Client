#include "aim_assist.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {

namespace {

using CandidateResult = AssociationCandidateResult;
constexpr double pi = 3.141592653589793;

const std::vector<TrackedAssociationCandidate>& candidates(
    const TrackedAssociationOptions& options, const TrackedAssociationFrame& frame) noexcept {
    return options.target_mode == 0 ? frame.players : frame.living;
}

bool valid_host(const TrackedAssociationFrame& frame) noexcept {
    return frame.player_available && frame.world_available && frame.settings_available;
}

const TrackedAssociationCandidate* find_candidate(const TrackedAssociationOptions& options,
                                                   const TrackedAssociationFrame& frame,
                                                   std::int32_t id) noexcept {
    const auto& list = candidates(options, frame);
    const auto found = std::find_if(list.begin(), list.end(),
                                    [id](const auto& candidate) { return candidate.id == id; });
    return found == list.end() ? nullptr : &*found;
}

float wrapped_delta(float angle) noexcept {
    angle = std::fmod(angle, 360.f);
    if (angle > 180.f) {
        angle -= 360.f;
    }
    if (angle < -180.f) {
        angle += 360.f;
    }
    return angle;
}

std::array<double, 3> eye_delta(const TrackedAssociationFrame& frame,
                                const TrackedAssociationCandidate& candidate) noexcept {
    return association_eye_delta({frame.player_position, frame.eye_height}, {candidate.position, candidate.eye_height});
}

CandidateResult check_candidate(const TrackedAssociationOptions& options, const TrackedAssociationFrame& frame,
                                const TrackedAssociationCandidate& candidate) noexcept {
    if (candidate.local_player) {
        return CandidateResult::excluded;
    }
    if (candidate.dead || candidate.health <= 0.f) {
        return CandidateResult::dead;
    }
    if (options.target_mode == static_cast<std::int32_t>(candidate.player)) {
        return CandidateResult::excluded;
    }
    if (candidate.player) {
        if ((!options.allow_invisible && candidate.invisible_to_player) ||
            (options.exclude_teammates && candidate.teammate) ||
            (options.exclude_listed && candidate.listed) ||
            (options.exclude_classified_players && candidate.classified_player)) {
            return CandidateResult::excluded;
        }
    } else if (!options.allow_invisible && candidate.invisible) {
        return CandidateResult::excluded;
    }
    if (options.require_line_of_sight && !candidate.line_of_sight) {
        return CandidateResult::obscured;
    }
    const auto delta = eye_delta(frame, candidate);
    if (!association_in_range(options, delta) || !association_in_angle(options, delta, frame.yaw, frame.pitch)) {
        return CandidateResult::outside_limits;
    }
    return CandidateResult::accepted;
}

std::int32_t retention_frames(float millis) noexcept {
    return truncate_int32(static_cast<double>(millis) / 50.0);
}

float apply_deadzone(float delta, float deadzone) noexcept {
    return delta > 0.0f ? std::fmax(delta - deadzone, 0.0f) : std::fmin(delta + deadzone, 0.0f);
}

void sample_turn_speed(float speed, float& previous, TurnInterpolation& interpolation) noexcept {
    if (speed != previous) {
        interpolation.range(speed * 0.9f, speed * 1.1f);
        previous = speed;
    }
}

std::optional<std::int32_t> select_target(const TrackedAssociationOptions& options,
                                          const TrackedAssociationFrame& frame) noexcept {
    std::optional<std::int32_t> selected;
    float nearest_squared = options.range * options.range;
    for (const auto& candidate : candidates(options, frame)) {
        if (check_candidate(options, frame, candidate) != CandidateResult::accepted || candidate.local_vehicle) {
            continue;
        }
        const double distance_squared = association_rank(eye_delta(frame, candidate));
        if (distance_squared > nearest_squared) {
            continue;
        }
        nearest_squared = static_cast<float>(distance_squared);
        selected = candidate.id;
    }
    return selected;
}

}

std::array<double, 3> association_eye_delta(const TrackedAssociationPose& local,
                                           const TrackedAssociationPose& target) noexcept {
    return {target.position[0] - local.position[0],
            (target.position[1] + target.eye_height) - (local.position[1] + local.eye_height),
            target.position[2] - local.position[2]};
}

bool association_in_range(const TrackedAssociationOptions& options, const std::array<double, 3>& delta) noexcept {
    const double distance_squared = (delta[2] * delta[2] + delta[1] * delta[1]) + delta[0] * delta[0];
    if (distance_squared > options.range * options.range) {
        return false;
    }
    const float minimum = options.extended_reach ? options.reach - 0.25f : 2.75f;
    return !options.minimum_range || !(distance_squared < minimum * minimum);
}

bool association_in_angle(const TrackedAssociationOptions& options, const std::array<double, 3>& delta,
                          float yaw, float pitch) noexcept {
    const double horizontal = std::sqrt(delta[0] * delta[0] + delta[2] * delta[2]);
    const float target_yaw = static_cast<float>(std::atan2(delta[2], delta[0]) * 180.0 / pi) - 90.f;
    const float target_pitch = static_cast<float>(std::atan2(delta[1], horizontal) * -180.0 / pi);
    const double yaw_delta = wrapped_delta(target_yaw - yaw);
    const double pitch_delta = wrapped_delta(target_pitch - pitch);
    const float angle = static_cast<float>(std::hypot(yaw_delta, pitch_delta));
    return !(angle > options.angular_limit);
}

double association_rank(const std::array<double, 3>& delta) noexcept {
    return (delta[1] * delta[1] + delta[0] * delta[0]) + delta[2] * delta[2];
}

void TrackedAssociation::clear_publication() noexcept {
    had_attack_ = false;
    has_attack_ = false;
    published_id_ = -1;
    clear_turn();
}

void TrackedAssociation::clear_target() noexcept {
    retained_id_ = 0;
    missed_frames_ = 0;
    retains_target_ = false;
    target_failed_ = false;
    target_dead_ = false;
    blocked_ = false;
}

std::optional<std::int32_t> TrackedAssociation::phase4_candidate_id(const TrackedAssociationOptions& options,
                                                                   const TrackedAssociationFrame& frame) const noexcept {
    if (!retains_target_ || blocked_ || (target_failed_ && !options.retain_until_attack_release) ||
        !frame.interaction_allowed || !valid_host(frame)) {
        return std::nullopt;
    }
    return retained_id_;
}

void TrackedAssociation::clear_phase4() noexcept {
    clear_publication();
}

std::optional<std::int32_t> TrackedAssociation::phase4(const TrackedAssociationOptions& options,
                                                       const TrackedAssociationFrame& frame) noexcept {
    const auto id = phase4_candidate_id(options, frame);
    if (!id || !find_candidate(options, frame, *id)) {
        clear_phase4();
        return std::nullopt;
    }
    return id;
}

void TrackedAssociation::phase6(const TrackedAssociationOptions& options,
                                 const TrackedAssociationFrame& frame) {
    phase6(options, frame, {
        [&] { return std::optional(frame.player_age); },
        [&] { return frame.attack_active(); },
        [&] { return std::optional(frame.held_item_passes); },
        [&] { return std::optional(frame.block_hit); },
        [&](std::int32_t id) {
            const auto* target = find_candidate(options, frame, id);
            return std::optional(target ? check_candidate(options, frame, *target) : CandidateResult::missing);
        },
        [&] { return frame.turn_sensitivity; },
        [&](std::optional<std::int32_t>& target) {
            target = select_target(options, frame);
            return true;
        },
    });
}

void TrackedAssociation::phase6(const TrackedAssociationOptions& options, const TrackedAssociationFrame& frame,
                                 const TrackedAssociationPhase6Inputs& inputs) {
    published_id_ = -1;
    if (!frame.interaction_allowed) {
        clear_publication();
        return;
    }
    if (!valid_host(frame)) {
        deactivate();
        return;
    }
    const auto age = inputs.player_age();
    if (!age) {
        deactivate();
        return;
    }
    const auto prior_age = last_player_age_;
    last_player_age_ = *age;
    if (*age < prior_age) {
        deactivate();
        return;
    }

    if (options.turn) {
        sample_turn_speed(options.turn->horizontal_speed, last_turn_speeds_[0], yaw_speed_);
        sample_turn_speed(options.turn->vertical_speed, last_turn_speeds_[1], pitch_speed_);
    }

    if (inputs.attack_active()) {
        frames_without_attack_ = 0;
    } else {
        ++frames_without_attack_;
    }
    had_attack_ = has_attack_;
    has_attack_ = frames_without_attack_ == 0;
    if (options.require_attack && !has_attack_) {
        deactivate();
        return;
    }
    const auto held = options.require_held_item ? inputs.held_item_passes() : std::optional(true);
    if (!held) {
        deactivate();
        return;
    }
    const auto hit = *held && options.pause_on_block_hit ? inputs.block_hit() : std::optional(false);
    if (!hit) {
        deactivate();
        return;
    }
    blocked_ = !*held || (*hit && has_attack_);
    if (blocked_) {
        clear_publication();
        return;
    }

    if (retains_target_) {
        const auto result = inputs.retained_target(retained_id_);
        if (!result) {
            deactivate();
            return;
        }
        if (*result != CandidateResult::missing) {
            target_dead_ = *result == CandidateResult::dead;
            target_failed_ = *result != CandidateResult::accepted;
            if (!target_failed_) {
                missed_frames_ = 0;
            }
        }
        const bool missing_or_failed = target_failed_ || *result == CandidateResult::missing;
        if (missing_or_failed &&
            static_cast<std::int32_t>(missed_frames_++) >= retention_frames(options.retention_millis)) {
            const bool released_attack = !has_attack_ && had_attack_;
            if (!options.retain_until_attack_release || target_dead_ || released_attack) {
                clear_target();
            }
        }
    }
    if (const auto sensitivity = inputs.turn_sensitivity()) {
        turn_step_ = mouse_sensitivity_step(*sensitivity);
    }
    if (!retains_target_) {
        clear_target();
        std::optional<std::int32_t> id;
        if (!inputs.select_target(id)) {
            deactivate();
            return;
        }
        if (id) {
            retained_id_ = *id;
            retains_target_ = true;
        }
    }
    if (retains_target_) {
        published_id_ = retained_id_;
    }
}

void TrackedAssociation::seed_turn(std::uint32_t perturbation, std::uint32_t horizontal,
                                   std::uint32_t vertical) noexcept {
    turn_random_.seed(perturbation);
    yaw_speed_ = TurnInterpolation(4.0f, 5.0f, horizontal);
    pitch_speed_ = TurnInterpolation(1.0f, 3.0f, vertical);
    // The captured constructor drew these samples from heap bytes before reseeding both streams.
    yaw_speed_.initialize_segments(horizontal ^ 0x9e3779b9U);
    pitch_speed_.initialize_segments(vertical ^ 0x85ebca6bU);
}

void TrackedAssociation::clear_turn() noexcept {
    pending_turn_ = {};
}

double TrackedAssociation::turn_unit() noexcept {
    const double low = static_cast<double>(turn_random_());
    const double high = static_cast<double>(turn_random_());
    return (high * 0x1p32 + low) * 0x1p-64;
}

void TrackedAssociation::accumulate_turn(const TrackedAssociationTurnOptions& options,
                                         const TrackedAssociationTurnSample& sample,
                                         double frame_seconds, bool modern) noexcept {
    const auto remaining = turn_countdown_--;
    if (remaining <= 1 || (remaining & 0x80000000U) != 0) {
        const auto bias = truncate_int32(std::floor((10.0f - std::fmin(5.0f, options.horizontal_speed)) * 20.0f));
        const auto delay = std::clamp(static_cast<std::int32_t>(turn_unit() * 200.0 + 150.0), 150, 350);
        turn_countdown_ = static_cast<std::uint32_t>(bias) + static_cast<std::uint32_t>(delay);
        perturbation_sign_ = -perturbation_sign_;
    }

    const double dx = sample.target[0] - sample.origin[0];
    const double dy = sample.target[1] - sample.origin[1];
    const double dz = sample.target[2] - sample.origin[2];
    const float yaw = static_cast<float>(std::atan2(dz, dx) * 180.0 / pi) - 90.0f;
    float yaw_error = wrapped_delta(yaw - static_cast<float>(sample.yaw + pending_turn_[0]));
    float pitch_error;
    if (options.adjust_pitch) {
        const float pitch = static_cast<float>(std::atan2(dy, std::sqrt(dx * dx + dz * dz)) * -180.0 / pi);
        const float current = static_cast<float>(sample.pitch + pending_turn_[1]);
        pitch_error = modern ? pitch - current : current - pitch;
    } else {
        const float numerator = static_cast<float>(turn_unit() * 2.0 + 1.0);
        const float denominator = static_cast<float>(turn_unit() * 5.0 + 15.0);
        pitch_error = (std::fmin(3.0f, numerator) * perturbation_sign_ - perturbation_sign_) /
                      std::fmin(20.0f, denominator);
    }

    const float half_deadzone = options.deadzone_degrees * 0.5f;
    const float deadzone = half_deadzone == 0.0f ? 1.5f : half_deadzone;
    yaw_error = apply_deadzone(yaw_error, deadzone);
    pitch_error = apply_deadzone(pitch_error, deadzone);
    if (yaw_error == 0.0f && pitch_error == 0.0f) {
        return;
    }
    const float seconds = static_cast<float>(frame_seconds);
    pending_turn_[0] += (yaw_error * yaw_speed_.advance(frame_seconds)) * seconds;
    pending_turn_[1] += (pitch_error * pitch_speed_.advance(frame_seconds)) * seconds;
}

std::array<float, 2> TrackedAssociation::turn(const TrackedAssociationTurnOptions& options,
                                              const std::optional<TrackedAssociationTurnSample>& sample,
                                              double frame_seconds, bool modern) noexcept {
    if (sample) {
        accumulate_turn(options, *sample, frame_seconds, modern);
    }
    if (turn_step_ == 0.0f) {
        return {};
    }
    return {quantize_mouse_turn(pending_turn_[0], turn_step_), quantize_mouse_turn(pending_turn_[1], turn_step_)};
}

void TrackedAssociation::deactivate() noexcept {
    clear_publication();
    clear_target();
}

std::int32_t TrackedAssociation::published_id() const noexcept {
    return published_id_;
}

}
