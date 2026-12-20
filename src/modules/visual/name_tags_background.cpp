#include "name_tags_background.hpp"

#include "hud_font_metrics.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {
namespace {

constexpr double degrees_to_radians = 0.017453292519943295;
constexpr float base_scale = -0.025f;
constexpr float scale_distance = 7.5f;

std::int32_t wrapped_range_squared(std::int32_t range) noexcept {
    const auto bits = static_cast<std::uint32_t>(range);
    const auto squared = bits * bits;
    return squared <= 0x7fffffffu ? static_cast<std::int32_t>(squared)
                                 : static_cast<std::int32_t>(static_cast<std::int64_t>(squared) - 0x100000000LL);
}

float text_width(const PlayerTagWords& words, const PlayerTagSettings& settings, bool gpu) noexcept {
    constexpr float gap = 2.0f;
    float width = words.display_width;
    if (settings.show_health) {
        if (words.score) {
            width += words.score_width;
            width += gap;
        }
        width += words.health_width;
        width += gap;
    }
    if (settings.show_distance) {
        width += gpu ? words.distance_width : gap;
        width += gpu ? gap : words.distance_width;
    }
    return width;
}

template<class Number>
Number interpolate(Number previous, Number current, float partial) noexcept {
    return previous + (current - previous) * partial;
}

template<class Number>
using Matrix = std::array<Number, 16>;

template<class Number>
using Point = std::array<Number, 3>;

template<class Number>
Matrix<Number> billboard(const Point<Number>& center, float yaw, float pitch) noexcept {
    const Number radians_per_degree = static_cast<Number>(degrees_to_radians);
    const Number y = -yaw * radians_per_degree;
    const Number x = pitch * radians_per_degree;
    const Number cy = std::cos(y), sy = std::sin(y);
    const Number cx = std::cos(x), sx = std::sin(x);
    return {cy, 0, -sy, 0,
            sy * sx, cx, cy * sx, 0,
            sy * cx, -sx, cy * cx, 0,
            center[0], center[1], center[2], 1};
}

template<class Number>
void scale(Matrix<Number>& matrix, Number x, Number y, Number z) noexcept {
    for (std::size_t row = 0; row < 4; ++row) {
        matrix[row] *= x;
        matrix[4 + row] *= y;
        matrix[8 + row] *= z;
    }
}

template<class Number>
void translate_xy(Matrix<Number>& matrix, Number x, Number y) noexcept {
    for (std::size_t row = 0; row < 4; ++row) {
        matrix[12 + row] += matrix[row] * x + matrix[4 + row] * y;
    }
}

template<class Number>
Number length_squared(const Point<Number>& position) noexcept {
    return position[0] * position[0] + position[1] * position[1] + position[2] * position[2];
}

bool cpu_visible(const Point<double>& center, const PlayerTagView& view) noexcept {
    const std::array<double, 2> xs{center[0] - 0.3, center[0] + 0.3};
    const std::array<double, 2> ys{center[1], center[1] + 1.8};
    const std::array<double, 2> zs{center[2] - 0.3, center[2] + 0.3};
    for (const auto& plane : view.frustum) {
        bool inside = false;
        for (double z : zs) {
            for (double y : ys) {
                for (double x : xs) {
                    const double side = plane[0] * x + plane[1] * y + plane[2] * z + plane[3];
                    // The x64 unordered comparison accepts a corner with an unordered result.
                    inside |= !(side <= 0.0);
                }
            }
        }
        if (!inside) {
            return false;
        }
    }
    return true;
}

}

PlayerTagPhase14Paths select_player_tag_phase14_paths(
    const std::vector<PlayerTagRecord>& primary, const PlayerTagSettings& settings,
    bool secondary_has_records, bool gpu_supported, bool gpu_has_instances,
    std::uint32_t& cpu_invocations) noexcept {
    if (!settings.enabled || !secondary_has_records) {
        return {};
    }
    const bool cpu = !gpu_supported || (settings.version < 37 && settings.legacy_host_text) ||
                     std::any_of(primary.begin(), primary.end(), [](const auto& record) { return !record.ready; });
    const bool immediate = cpu && cpu_invocations >= 4u && cpu_invocations <= 0x7fffffffu;
    cpu_invocations += cpu;
    return {gpu_supported && gpu_has_instances, immediate, immediate && !gpu_supported};
}

std::optional<PlayerTagCpuPose> layout_player_tag_cpu_pose(const PlayerTagRecord& record,
                                                          const PlayerTagView& view,
                                                          const PlayerTagSettings& settings) noexcept {
    if ((settings.range_limit != 0 && record.range_squared > wrapped_range_squared(settings.range_limit)) ||
        (!settings.show_invisible && record.invisible) ||
        (settings.exclusions_enabled && settings.hide_excluded && record.excluded)) {
        return std::nullopt;
    }

    Point<double> center{};
    for (std::size_t axis = 0; axis < center.size(); ++axis) {
        center[axis] = interpolate(record.previous_position[axis], record.position[axis], view.partial_tick);
    }
    if (settings.version >= 25) {
        center[1] -= view.cpu_eye_height.value_or(
            interpolate(view.previous_eye_height, view.eye_height, view.partial_tick));
    }
    if (!cpu_visible(center, view)) {
        return std::nullopt;
    }

    const double distance = std::sqrt(length_squared(center));
    if (record.sneaking && settings.version < 17) {
        center[1] -= 0.125f;
    } else if (record.scoreboard && record.distance_squared < 100.0) {
        center[1] += 0.2760000228881836f;
    }
    const float crouch = view.alternate_sneaking_offset ? 0.25f : -0.225f;
    center[1] += record.height + 0.5f - (record.sneaking ? crouch : 0.f);
    const float pitch = view.perspective == 2 && settings.version >= 16 ? -view.pitch : view.pitch;
    auto model = billboard(center, view.yaw, pitch);
    const double scale_factor = base_scale;
    scale(model, scale_factor, scale_factor, scale_factor);
    if (!settings.fixed_scale && distance > scale_distance) {
        const double distant_scale = static_cast<float>(distance / scale_distance);
        scale(model, distant_scale, distant_scale, distant_scale);
    }
    const bool host_text = settings.version < 37 && (settings.legacy_host_text || !record.ready);
    if (!host_text) {
        translate_xy(model, 0.0, 1.0);
    }
    return PlayerTagCpuPose{model, host_text};
}

PlayerTagGpuDimensions player_tag_gpu_dimensions(const PlayerTagWords& words,
                                                  const PlayerTagSettings& settings) noexcept {
    const float half_width = settings.enabled ? 0.5f * std::ceil(text_width(words, settings, true) + 4.f) : 0.f;
    return {half_width, hud_text_line_height(player_tag_font_size) * 0.5f + 1.f};
}

PlayerTagBackground layout_player_tag_cpu_background(const PlayerTagCpuPose& pose,
                                                      const PlayerTagWords& words,
                                                      const PlayerTagSettings& settings,
                                                      bool translucent) noexcept {
    const float width = std::ceil(text_width(words, settings, false)) + 2.f;
    const float half_height = (hud_text_line_height(player_tag_font_size) + 1.f) * 0.5f;
    auto model = pose.model;
    translate_xy(model, 0.0, static_cast<double>(half_height - 2.f));
    scale(model, static_cast<double>(width * 0.5f), static_cast<double>(half_height), 0.0);
    const float gray = translucent ? 0.f : 0.1f;
    return {model, {gray, gray, gray, translucent ? 0.6f : 1.f}};
}

std::optional<PlayerTagBackground> layout_player_tag_gpu_background(const PlayerTagRecord& record,
                                                                    const PlayerTagView& view,
                                                                    const PlayerTagSettings& settings,
                                                                    bool translucent) noexcept {
    const auto pack = [](const auto& point) {
        return std::array{static_cast<float>(point[0]), static_cast<float>(point[1]), static_cast<float>(point[2]), 0.f};
    };
    const PlayerTagGpuBackgroundInput input{
        pack(record.position), pack(record.previous_position), player_tag_gpu_dimensions(record.words, settings),
        record.height, record.sneaking, record.scoreboard, settings.fixed_scale,
    };
    return layout_player_tag_gpu_background(input, view, settings, translucent);
}

std::optional<PlayerTagBackground> layout_player_tag_gpu_background(const PlayerTagGpuBackgroundInput& input,
                                                                    const PlayerTagView& view,
                                                                    const PlayerTagSettings& settings,
                                                                    bool translucent) noexcept {
    if (!settings.enabled) {
        return std::nullopt;
    }
    Point<float> center{};
    for (std::size_t axis = 0; axis < center.size(); ++axis) {
        center[axis] = interpolate(input.previous_position[axis], input.position[axis], view.partial_tick);
    }
    if (settings.version > 25) {
        center[1] -= interpolate(view.previous_eye_height, view.eye_height, view.partial_tick);
    }
    if (input.sneaking) {
        center[1] -= 0.125f;
    }
    for (const auto& plane : view.frustum) {
        const float side = plane[0] * center[0] + plane[1] * center[1] + plane[2] * center[2] + plane[3];
        if (side <= -2.f) {
            return std::nullopt;
        }
    }

    const float distance = length_squared(center);
    const float range = static_cast<float>(wrapped_range_squared(settings.range_limit));
    if (range > 0.f && distance / 16.f > range) {
        return std::nullopt;
    }
    if (input.scoreboard && distance < 100.f) {
        center[1] += 0.2760000345f;
    }
    center[1] += input.height + 0.5f - (input.sneaking ? 0.25f : 0.f);
    auto model = billboard(center, view.yaw, view.pitch);
    scale(model, base_scale, base_scale, base_scale);
    if (!input.fixed_scale && distance > 56.25f) {
        const float distant_scale = std::sqrt(distance) / scale_distance;
        scale(model, distant_scale, distant_scale, distant_scale);
    }
    const auto [half_width, half_height] = input.dimensions;
    translate_xy(model, -0.5f, half_height - 2.f);
    scale(model, half_width, half_height, 1.f);
    PlayerTagBackground result{};
    std::copy(model.begin(), model.end(), result.model.begin());
    result.rgba = {0.1f, 0.1f, 0.1f, translucent ? 0.5f : 1.f};
    return result;
}

}
