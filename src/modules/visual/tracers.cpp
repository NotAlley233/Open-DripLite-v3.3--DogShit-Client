#include "tracers.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace opendrip {
namespace {

using Matrix = std::array<double, 16>;
using Position = std::array<double, 3>;
using Color = std::array<float, 3>;

constexpr Matrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr float pi = 3.1415927f;
constexpr double radians_per_degree = 0.017453292519943295;

void translate(Matrix& matrix, const Position& offset) {
    for (std::size_t row = 0; row < 4; ++row) {
        matrix[12 + row] += (matrix[row] * offset[0] + matrix[4 + row] * offset[1]) +
                            matrix[8 + row] * offset[2];
    }
}

void rotate(Matrix& matrix, float angle, std::size_t axis) {
    const double radians = static_cast<double>(angle) * radians_per_degree;
    const double cosine = std::cos(radians);
    const double sine = std::sin(radians);
    const std::size_t a = ((axis + 1) % 3) * 4;
    const std::size_t b = ((axis + 2) % 3) * 4;
    for (std::size_t row = 0; row < 4; ++row) {
        const double x = matrix[a + row];
        const double y = matrix[b + row];
        matrix[a + row] = x * cosine + y * sine;
        matrix[b + row] = y * cosine - x * sine;
    }
}

void apply_bobbing(Matrix& matrix, const PlayerTracerView& view) {
    const float phase = (view.walk_phase - view.previous_walk_phase) * view.partial_tick + view.walk_phase;
    const float amount = (view.bob_amount - view.previous_bob_amount) * view.partial_tick + view.previous_bob_amount;
    const float radians = phase * -pi;
    const float sine = static_cast<float>(std::sin(static_cast<double>(radians)));
    const float cosine = static_cast<float>(std::cos(static_cast<double>(radians)));
    translate(matrix, {sine * amount * -0.5f, std::abs(cosine * amount), 0});
    rotate(matrix, sine * amount * 3.0f, 2);
    const float tilted_radians = radians - 0.2f;
    const float tilted_cosine = static_cast<float>(std::cos(static_cast<double>(tilted_radians)));
    rotate(matrix, std::abs(tilted_cosine * amount) * 5.0f, 0);
}

Matrix base_view(const PlayerTracerView& view) {
    Matrix matrix = view.model_view;
    if (view.version < 24 && view.view_bobbing && view.legacy_unbobbed_model_view) {
        matrix = *view.legacy_unbobbed_model_view;
    }
    if (view.perspective == 0) {
        if (view.version > 30) {
            matrix = identity;
            translate(matrix, {0, 0, -0.15f});
            if (view.view_bobbing) {
                apply_bobbing(matrix, view);
            }
            rotate(matrix, view.pitch, 0);
            rotate(matrix, view.yaw + 180.0f, 1);
        } else if (view.version >= 17) {
            const float pitch = view.version == 23 ? -view.pitch : view.pitch;
            translate(matrix, {0, view.eye_height, 0});
            rotate(matrix, -view.yaw, 1);
            rotate(matrix, -pitch, 0);
            translate(matrix, {0, 0, 0.15f});
            rotate(matrix, pitch, 0);
            rotate(matrix, view.yaw, 1);
            translate(matrix, {0, -view.eye_height, 0});
        }
    }
    if (view.version != 13 && view.version <= 30) {
        translate(matrix, {0, view.eye_height, 0});
    }
    return matrix;
}

Color tracer_color(const PlayerArrowRecord& player, const PlayerArrowSettings& settings) {
    if (player.roster_match && settings.roster_rgb) {
        return *settings.roster_rgb;
    }
    if (player.teammate && settings.teammate_rgb) {
        return *settings.teammate_rgb;
    }
    if (player.associated) {
        return settings.associated_rgb;
    }
    if (!settings.color_by_distance) {
        return settings.fixed_rgb.value_or(player.dynamic_rgb);
    }
    const double distance = std::clamp(player.distance_squared, 225.0, 900.0);
    const float hue = static_cast<float>((distance - 225.0) * 120.0 / 675.0);
    const float middle = 1.0f - std::abs((hue / 60.0f) - 1.0f);
    return hue < 60.0f ? Color{1.0f, middle, 0.0f} : Color{middle, 1.0f, 0.0f};
}

}

std::optional<PlayerTracer> layout_player_tracer(const PlayerArrowRecord& player, const PlayerTracerView& view,
                                                const PlayerArrowSettings& settings) {
    if (settings.mode != 0 || (!settings.show_invisible && player.invisible)) {
        return std::nullopt;
    }
    const auto limit = static_cast<std::uint32_t>(settings.distance_limit);
    const std::uint32_t squared_bits = limit * limit;
    std::int32_t limit_squared = 0;
    std::memcpy(&limit_squared, &squared_bits, sizeof(limit_squared));
    if (limit && player.scaled_distance_squared > limit_squared) {
        return std::nullopt;
    }

    Position target{};
    for (std::size_t axis = 0; axis < target.size(); ++axis) {
        target[axis] = (player.position[axis] - player.previous_position[axis]) * view.partial_tick +
                       player.previous_position[axis];
    }
    if (view.version >= 25) {
        target[1] -= view.eye_height;
    }
    if (view.version >= 31) {
        target[1] += view.eye_height;
    } else if (view.version == 13) {
        target[1] += view.eye_height + 1.52f;
    }

    auto matrix = base_view(view);
    for (std::size_t axis = 0; axis < target.size(); ++axis) {
        for (std::size_t row = 0; row < 4; ++row) {
            matrix[axis * 4 + row] *= target[axis];
        }
    }
    const auto [red, green, blue] = tracer_color(player, settings);
    PlayerTracer tracer{{}, {red, green, blue, 1.0f}};
    std::copy(matrix.begin(), matrix.end(), tracer.model_view.begin());
    if (!std::all_of(tracer.model_view.begin(), tracer.model_view.end(), [](float value) { return std::isfinite(value); })) {
        return std::nullopt;
    }
    return tracer;
}

}
