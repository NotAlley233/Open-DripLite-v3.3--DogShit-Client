#include "fake_lag.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {
namespace {

using Matrix = std::array<double, 16>;

void translate_unit_box(Matrix& model) {
    for (std::size_t row = 0; row < 4; ++row) {
        model[12 + row] = ((-0.5 * model[row] + -0.5 * model[4 + row]) +
                           -0.5 * model[8 + row]) + model[12 + row];
    }
}

Matrix center_box(const PositionTrailPoint& center) {
    constexpr float width = 0.05f;
    Matrix model{
        width, 0, 0, 0,
        0, width, 0, 0,
        0, 0, width, 0,
        center[0], center[1], center[2], 1,
    };
    translate_unit_box(model);
    return model;
}

double length(const PositionTrailPoint& offset) {
    return std::sqrt((offset[0] * offset[0] + offset[1] * offset[1]) + offset[2] * offset[2]);
}

std::int32_t subtract_wrapped(std::int32_t left, std::int32_t right) noexcept {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) - static_cast<std::uint32_t>(right));
}

Matrix segment_box(const PositionTrailPoint& center, const PositionTrailPoint& offset) {
    constexpr double radians_per_degree = 0.017453292519943295;
    constexpr float degrees_per_radian = 57.2957763671875f;
    constexpr float width = 0.025f;
    const double distance = length(offset);
    const double inverse_length = 1.0 / distance;
    const double dx = offset[0] * inverse_length;
    const double dy = offset[1] * inverse_length;
    const double dz = inverse_length * offset[2];
    const float degrees = static_cast<float>(std::acos((dx * 0.0 + dy * 0.0) + dz)) * degrees_per_radian;
    const double zero_z = dz * 0.0;
    const PositionTrailPoint axis{
        static_cast<float>(zero_z - dy), static_cast<float>(dx - zero_z),
        static_cast<float>(dy * 0.0 + dx * -0.0),
    };
    // The original also normalizes the zero cross product for movement parallel to Z.
    const double inverse_axis_length = 1.0 / length(axis);
    const double x = axis[0] * inverse_axis_length;
    const double y = axis[1] * inverse_axis_length;
    const double z = inverse_axis_length * axis[2];
    const double cosine = std::cos(degrees * radians_per_degree);
    const double sine = std::sin(degrees * radians_per_degree);
    const double one_minus_cosine = 1.0 - cosine;
    const double xc = x * one_minus_cosine;
    const double yc = y * one_minus_cosine;
    const double zc = z * one_minus_cosine;
    const double xs = x * sine;
    const double ys = y * sine;
    const double zs = z * sine;
    const std::array<PositionTrailPoint, 3> rotation{{
        {xc * x + cosine, xc * y + zs, xc * z - ys},
        {yc * x - zs, yc * y + cosine, yc * z + xs},
        {x * zc + ys, y * zc - xs, zc * z + cosine},
    }};
    const PositionTrailPoint scales{width, width, static_cast<float>(distance)};
    Matrix model{};
    for (std::size_t column = 0; column < 3; ++column) {
        // The original multiplies each rotation column by the current identity basis.
        const auto& values = rotation[column];
        for (std::size_t row = 0; row < 4; ++row) {
            model[4 * column + row] = ((values[0] * (row == 0) + values[1] * (row == 1)) +
                                       values[2] * (row == 2)) * scales[column];
        }
    }
    model[12] = center[0];
    model[13] = center[1];
    model[14] = center[2];
    model[15] = 1.0;
    translate_unit_box(model);
    return model;
}

}

bool is_within_position_trail_range(const PositionTrailPoint& player, const PositionTrailPoint& candidate) noexcept {
    const double dx = candidate[0] - player[0];
    const double dy = candidate[1] - player[1];
    const double dz = candidate[2] - player[2];
    return dz * dz + (dy * dy + dx * dx) <= 49.0;
}

void PositionTrailCapture::clear_path() noexcept {
    anchor_ = {};
    samples_.clear();
}

void PositionTrailCapture::stop() noexcept {
    clear_path();
    event_count_ = 0;
    active_ = false;
}

void PositionTrailCapture::reset() noexcept {
    // The frame reset leaves the release countdown and alternate sampling state intact.
    stop();
    stage_skip_ = 0;
    held_ = false;
    toggled_ = false;
    weapon_latched_ = false;
}

void PositionTrailCapture::activate_for_test(const PositionTrailPoint& point) noexcept {
    anchor_ = point;
    samples_.assign(1, point);
    event_count_ = 0;
    stage_skip_ = 0;
    release_countdown_ = 0;
    weapon_latched_ = true;
    alternate_phase_ = false;
    active_ = true;
}

NativeWriteMode PositionTrailCapture::query_delay(bool allowed, bool alternate, std::int32_t configured_delay,
                                                  std::int32_t& milliseconds) noexcept {
    if (!allowed) {
        return NativeWriteMode::pass;
    }
    if (release_countdown_ > 0) {
        --release_countdown_;
        return NativeWriteMode::pass;
    }
    milliseconds = configured_delay;
    return stage_skip_ <= 0 && active_ && (!alternate || alternate_phase_)
        ? NativeWriteMode::hold : NativeWriteMode::timed;
}

bool PositionTrailCapture::query_read(const PositionTrailCaptureSettings& settings, bool allowed,
                                      bool hold_reads) const noexcept {
    return allowed && (settings.mode == 4 || hold_reads) && stage_skip_ <= 0 && active_ &&
           (!settings.alternate_sampling || alternate_phase_);
}

bool PositionTrailCapture::seed(const PositionTrailPositionReader& read_position,
                                const std::function<std::int64_t()>& unix_microseconds) {
    const auto position = read_position();
    if (!position) {
        reset();
        return false;
    }
    samples_.assign(1, *position);
    anchor_ = *position;
    last_sample_ms_ = static_cast<std::uint64_t>(unix_microseconds() / 1000);
    return true;
}

void PositionTrailCapture::handle_key(const PositionTrailCaptureSettings& settings, std::int32_t key,
                                      bool was_down, bool pressed) noexcept {
    if (key != settings.activation_key) {
        return;
    }
    if (settings.mode == 1 && held_ != pressed && (!pressed || !was_down)) {
        held_ = pressed;
        event_count_ = 0;
    }
    if (settings.mode == 2 && pressed && !was_down) {
        toggled_ = !toggled_;
        event_count_ = 0;
    }
}

void PositionTrailCapture::stage6(const PositionTrailCaptureSettings& settings, const PositionTrailCaptureFrame& frame,
                                  const std::function<std::int64_t()>& unix_microseconds,
                                  const std::function<double()>& alternate_random,
                                  const std::function<std::optional<bool>()>& has_nearby_player) {
    if (!frame.ready) {
        reset();
        return;
    }
    const auto previous_count = static_cast<std::int64_t>(event_count_++);
    if (active_ && (previous_count >= 400 || previous_count >= settings.event_limit)) {
        stop();
        release_countdown_ = 10;
        stage_skip_ = 2;
    }
    const auto previous_skip = stage_skip_;
    stage_skip_ = subtract_wrapped(stage_skip_, 1);
    if (previous_skip > 1) {
        return;
    }

    if (settings.require_weapon) {
        const auto holds_weapon = frame.holds_weapon();
        if (!holds_weapon) {
            reset();
            return;
        }
        if (!*holds_weapon) {
            if (weapon_latched_) {
                reset();
            }
            release_countdown_ = 5;
            return;
        }
    }
    if (!weapon_latched_) {
        event_count_ = 0;
        stage_skip_ = 0;
        weapon_latched_ = true;
    }

    if (settings.alternate_sampling && static_cast<std::int64_t>(event_count_) >= alternate_length_) {
        event_count_ = 0;
        if (!alternate_phase_) {
            if (!seed(frame.position, unix_microseconds)) {
                return;
            }
            alternate_phase_ = true;
            const double duration = alternate_random() * 5.0 + 5.0;
            alternate_length_ = duration >= 5.0 && duration < 2147483648.0
                ? static_cast<std::int32_t>(std::min(duration, 10.0)) : 5;
        } else {
            alternate_phase_ = false;
            clear_path();
            alternate_length_ = 2;
            release_countdown_ = 5;
        }
    }

    if (settings.cancel_on_recent_attack) {
        const auto age = frame.counter(PositionTrailCounter::player_age);
        const auto last_attack = age ? frame.counter(PositionTrailCounter::last_attacker_age) : std::nullopt;
        if (!last_attack) {
            reset();
            return;
        }
        if (subtract_wrapped(*age, *last_attack) <= 1) {
            stop();
            release_countdown_ = 5;
            return;
        }
    }
    const bool automatic_mode = settings.mode == 3 || settings.mode == 4;
    if (settings.cancel_on_damage && !automatic_mode && (active_ || settings.check_damage_while_inactive)) {
        const auto hurt_time = frame.counter(PositionTrailCounter::hurt_time);
        if (!hurt_time) {
            reset();
            return;
        }
        if (*hurt_time > 0) {
            stop();
            release_countdown_ = 3;
            return;
        }
    }

    const auto start = [&] {
        if (!seed(frame.position, unix_microseconds)) {
            return false;
        }
        event_count_ = 0;
        active_ = true;
        return true;
    };
    switch (settings.mode) {
    case 1:
        if (!held_) {
            stop();
        } else if (!active_ && release_countdown_ <= 0 && !start()) {
            return;
        }
        break;
    case 2:
        if (!toggled_) {
            stop();
        } else if (!active_ && !start()) {
            return;
        }
        break;
    case 3:
        if (active_) {
            const auto hurt_time = frame.counter(PositionTrailCounter::hurt_time);
            if (!hurt_time) {
                reset();
                return;
            }
            if (*hurt_time > 0) {
                stop();
                release_countdown_ = 3;
                return;
            }
        } else if (release_countdown_ <= 0) {
            const auto nearby_player = settings.test_nearby_override
                ? std::optional<bool>(true) : has_nearby_player();
            if (!nearby_player) {
                reset();
                return;
            }
            if (*nearby_player && !start()) {
                return;
            }
        }
        break;
    case 4: {
        const auto hurt_time = frame.counter(PositionTrailCounter::hurt_time);
        const auto last_attack = hurt_time ? frame.counter(PositionTrailCounter::last_attacker_age) : std::nullopt;
        const auto age = last_attack ? frame.counter(PositionTrailCounter::player_age) : std::nullopt;
        if (!age) {
            reset();
            return;
        }
        if (subtract_wrapped(*age, *last_attack) <= 3) {
            hurt_increases_ = 0;
            if (active_) {
                stop();
                release_countdown_ = 3;
            }
        } else if (*hurt_time > 0 && *hurt_time > previous_hurt_time_) {
            const auto previous_increases = hurt_increases_;
            hurt_increases_ = subtract_wrapped(hurt_increases_, -1);
            if (previous_increases >= 0 && !active_ && !start()) {
                return;
            }
        }
        previous_hurt_time_ = *hurt_time;
        break;
    }
    default:
        break;
    }

    if (settings.show_trail && active_) {
        const auto now_ms = static_cast<std::uint64_t>(unix_microseconds() / 1000);
        // The elapsed comparison wraps on a backwards clock. An append records a fresh read.
        if (now_ms - last_sample_ms_ >= 250) {
            const auto position = frame.position();
            if (!position) {
                reset();
                return;
            }
            samples_.push_back(*position);
            last_sample_ms_ = static_cast<std::uint64_t>(unix_microseconds() / 1000);
        }
    }
}

PositionTrailLayout layout_position_trail(const PositionTrailSettings& settings, const PositionTrailView& view,
                                          const PositionTrailPoint& anchor,
                                          const std::vector<PositionTrailPoint>& samples) {
    if (!settings.active || !settings.show_trail || samples.empty() || !view.frame_ready) {
        return {};
    }

    PositionTrailLayout result;
    result.composite_outline = settings.effect_mode == 0;
    result.color = {settings.rgb[0], settings.rgb[1], settings.rgb[2], result.composite_outline ? 1.0f : 0.5f};
    auto origin = view.origin;
    if (view.version_selection == 13) {
        origin[1] += 1.52;
    }
    const double height_offset = view.player_height * 0.5f;
    auto previous = anchor;
    for (const auto& sample : samples) {
        if (sample == previous) {
            continue;
        }
        const PositionTrailPoint offset{sample[0] - previous[0], sample[1] - previous[1], sample[2] - previous[2]};
        const PositionTrailPoint center{
            (previous[0] + sample[0]) * 0.5 - origin[0],
            ((previous[1] + sample[1]) * 0.5 - origin[1]) + height_offset,
            (previous[2] + sample[2]) * 0.5 - origin[2],
        };
        result.boxes.push_back(segment_box(center, offset));
        if (result.composite_outline) {
            result.boxes.push_back(center_box(center));
        }
        previous = sample;
    }
    return result;
}

}
