#include "tracers_arrows.hpp"
#include "hud_ease.hpp"
#include "player_esp_skeleton.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace opendrip {
namespace {

using Color = std::array<float, 3>;

std::array<double, 4> transform(const FireballWarningMatrix& matrix, const std::array<double, 4>& point) {
    std::array<double, 4> result;
    // Preserve the projection helper's pairwise sum at the far plane.
    for (std::size_t axis = 0; axis < result.size(); ++axis) {
        result[axis] = (matrix[axis + 8] * point[2] + matrix[axis + 12] * point[3]) +
                       (matrix[axis] * point[0] + matrix[axis + 4] * point[1]);
    }
    return result;
}

constexpr double degrees = 57.29577951308232;

struct ArrowPosition {
    double x, y, rotation;
};

bool inside_viewport(double x, double y, float width, float height) {
    return x >= 8.0 && x <= width - 8.0f && y >= 10.0 && y <= height - 10.0f;
}

double clip_arrow_axis(double position, float extent, float inset) {
    const float upper = extent - inset;
    // Compare the original position against the upper edge even when the insets overlap.
    return position > upper ? upper : std::max(position, static_cast<double>(inset));
}

ArrowPosition centered_arrow(double x, double y, double depth, float width, float height, float distance) {
    const float center_x = width * 0.5f;
    const float center_y = height * 0.5f;
    float dx = static_cast<float>(x) - center_x;
    float dy = (height - static_cast<float>(y)) - center_y;
    const float inverse_length = 1.0f / std::sqrt(dx * dx + dy * dy);
    dx *= inverse_length;
    dy *= inverse_length;
    if (depth > 1.0) {
        dx = -dx;
        dy = -dy;
    }
    const float scale = distance * 0.5f + 0.5f;
    const float rotation = (std::atan2(dy, dx) * static_cast<float>(degrees) + 90.0f) + 180.0f;
    return {center_x + (dx * 35.0f) * scale, center_y + (dy * 35.0f) * scale, rotation};
}

ArrowPosition projected_arrow(double x, double y, double depth, float width, float height) {
    const double center_x = width * 0.5f;
    const double center_y = height * 0.5f;
    double dx = x - center_x;
    double dy = y - center_y;
    const double inverse_length = 1.0 / std::sqrt(dx * dx + dy * dy);
    dx *= inverse_length;
    dy *= inverse_length;

    if (!inside_viewport(x, y, width, height) || depth >= 1.0) {
        if (depth > 1.0) {
            dx = -dx;
            dy = -dy;
        }
        const float reach = std::max(width, height) * 0.5f;
        x = clip_arrow_axis(center_x + dx * reach, width, 8.0f);
        y = clip_arrow_axis(center_y + dy * reach, height, 10.0f);
        return {x, y, (std::atan2(dy, dx) * degrees + 90.0) + 180.0};
    }

    const double margin = std::min({x - 9.0, y - 11.0, width - x - 9.0, height - y - 11.0});
    if (margin >= 20.0) {
        return {x, y, 0.0};
    }
    const double angle = (std::atan2(dy, dx) * degrees + 90.0) + 180.0;
    const double difference = 180.0 - angle;
    const double turn = (difference - std::floor(difference / 360.0) * 360.0) - 180.0;
    return {x, y, angle + turn * std::clamp(margin / 20.0, 0.0, 1.0)};
}

Color rgb_to_hsv(const Color& rgb) {
    const auto [red, green, blue] = rgb;
    const float high = std::max({red, green, blue});
    const float low = std::min({red, green, blue});
    const float span = high - low;
    float hue = 0;
    if (span > 0) {
        if (high == red) {
            const float ratio = (green - blue) / span;
            hue = (ratio - std::floor(ratio / 6.0f) * 6.0f) * 60.0f;
        } else if (high == green) {
            hue = ((blue - red) / span + 2.0f) * 60.0f;
        } else {
            hue = ((red - green) / span + 4.0f) * 60.0f;
        }
    }
    if (hue < 0) {
        hue += 360.0f;
    }
    return {hue, high == 0 ? 0 : span / high, high};
}

Color hsv_to_rgb(const Color& hsv) {
    const auto [hue, saturation, value] = hsv;
    const float chroma = saturation * value;
    const float sector = hue / 60.0f;
    const float middle = (1.0f - std::abs(sector - 2.0f * std::floor(0.5f * sector) - 1.0f)) * chroma;
    const float base = value - chroma;
    if (hue < 60.0f) {
        return {chroma + base, middle + base, base};
    }
    if (hue < 120.0f) {
        return {middle + base, chroma + base, base};
    }
    if (hue < 180.0f) {
        return {base, chroma + base, middle + base};
    }
    if (hue < 240.0f) {
        return {base, middle + base, chroma + base};
    }
    if (hue < 300.0f) {
        return {middle + base, base, chroma + base};
    }
    return {chroma + base, base, middle + base};
}

float pulse_brightness(double distance_squared, std::uint64_t now_ms) {
    double period = 1200.0;
    if (distance_squared < 56.25) {
        period = 350.0;
    } else if (distance_squared < 140.625) {
        period = 775.0;
    }
    return hud_sine_wave(now_ms, period) * 0.7f + 0.3f;
}

Color arrow_color(const PlayerArrowRecord& player, const PlayerArrowSettings& settings, std::uint64_t now_ms) {
    if (player.roster_match && settings.roster_rgb) {
        return *settings.roster_rgb;
    }
    if (player.teammate && settings.teammate_rgb) {
        return *settings.teammate_rgb;
    }
    if (player.associated) {
        return settings.associated_rgb;
    }
    Color hsv;
    if (settings.color_by_distance) {
        const double bounded = std::clamp(player.distance_squared, 225.0, 900.0);
        hsv = {static_cast<float>((bounded - 225.0) * 120.0 / 675.0), 1.0f, 1.0f};
    } else {
        hsv = rgb_to_hsv(settings.fixed_rgb.value_or(player.dynamic_rgb));
    }
    if (settings.pulse_nearby && player.distance_squared < 225.0) {
        hsv[2] = pulse_brightness(player.distance_squared, now_ms);
    }
    return hsv_to_rgb(hsv);
}

}

PlayerArrowRecord player_arrow_record(const PlayerSkeletonRecord& record) noexcept {
    return {record.position, record.previous_position, record.distance_squared, record.scaled_distance_squared,
            record.height, record.dynamic_rgb, record.sneaking, record.invisible, record.roster_match,
            record.teammate, record.associated};
}

std::optional<FireballWarningArrow> layout_player_arrow(const PlayerArrowRecord& player,
                                                      const FireballWarningCamera& camera,
                                                      const PlayerArrowSettings& settings,
                                                      int version, float width, float height,
                                                      std::uint64_t now_ms) {
    const bool centered = settings.mode == 1;
    if ((!centered && settings.mode != 2) || !camera.has_projection || !(width > 0 && height > 0) ||
        (!settings.show_invisible && player.invisible)) {
        return std::nullopt;
    }
    const auto limit = static_cast<std::uint32_t>(settings.distance_limit);
    const std::uint32_t squared_bits = limit * limit;
    std::int32_t limit_squared = 0;
    std::memcpy(&limit_squared, &squared_bits, sizeof(limit_squared));
    if (limit && player.scaled_distance_squared > limit_squared) {
        return std::nullopt;
    }

    std::array<double, 4> position{0, 0, 0, 1};
    for (std::size_t axis = 0; axis < player.position.size(); ++axis) {
        position[axis] = player.previous_position[axis] +
                         (player.position[axis] - player.previous_position[axis]) * camera.partial;
    }
    position[1] -= version >= 26 ? camera.eye_height : 0.0;
    if (centered) {
        position[1] += player.height;
    } else {
        position[1] += (player.height + 0.5 - (player.sneaking ? 0.25 : 0.0)) + 0.25;
    }

    const auto clip = transform(camera.projection, transform(camera.model_view, position));
    const double x = (clip[0] / clip[3] * 0.5 + 0.5) * width;
    const double y = (clip[1] / clip[3] * 0.5 + 0.5) * height;
    const double depth = clip[2] / clip[3] * 0.5 + 0.5;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(depth) ||
        (settings.hide_onscreen && depth < 1.0 &&
         inside_viewport(x, centered ? y : height - y, width, height))) {
        return std::nullopt;
    }

    const auto arrow = centered ? centered_arrow(x, y, depth, width, height, settings.distance_adjustment)
                                : projected_arrow(x, height - y, depth, width, height);
    if (!std::isfinite(arrow.x) || !std::isfinite(arrow.y) || !std::isfinite(arrow.rotation)) {
        return std::nullopt;
    }
    const auto color = arrow_color(player, settings, now_ms);
    const float alpha = static_cast<float>((std::clamp(player.distance_squared, 100.0, 1600.0) - 100.0) / 1500.0)
                        * -0.85f + 1.0f;
    const float scale = settings.scale_adjustment * 0.5f + 0.5f;
    return FireballWarningArrow{static_cast<float>(arrow.x), static_cast<float>(arrow.y),
                                (centered ? 6.0f : 8.0f) * scale, (centered ? 7.5f : 10.0f) * scale,
                                static_cast<float>(arrow.rotation), color[0], color[1], color[2], alpha};
}

}
