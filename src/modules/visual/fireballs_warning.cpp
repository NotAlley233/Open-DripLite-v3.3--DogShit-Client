#include "fireballs_warning.hpp"
#include "hud_ease.hpp"

#include <algorithm>
#include <cmath>

namespace opendrip {

bool fireball_approaching(const FireballWarningEntity& entity, const FireballWarningCamera& camera) {
    const double dx = entity.position[0] - camera.position[0];
    const double dy = entity.position[1] - camera.position[1];
    const double dz = entity.position[2] - camera.position[2];
    const double distance = dx * dx + dy * dy + dz * dz;
    if (!(distance >= 9.0) || !std::isfinite(distance)) {
        return false;
    }
    const double vx = static_cast<float>(entity.velocity[0]);
    const double vy = static_cast<float>(entity.velocity[1]);
    const double vz = static_cast<float>(entity.velocity[2]);
    const double speed = std::sqrt(vx * vx + vy * vy + vz * vz);
    if (!(speed > 0.0) || !std::isfinite(speed)) {
        return false;
    }
    const double inverse_speed = 1.0 / speed;
    const double inverse_distance = 1.0 / std::sqrt(distance);
    return (vx * inverse_speed) * (dx * inverse_distance) +
           (vy * inverse_speed) * (dy * inverse_distance) +
           (vz * inverse_speed) * (dz * inverse_distance) < 0.0;
}

namespace {

std::array<double, 4> transform(const FireballWarningMatrix& matrix, const std::array<double, 4>& vector) {
    std::array<double, 4> result{};
    // Preserve the sample's rounding at the far plane.
    for (std::size_t row = 0; row < result.size(); ++row) {
        result[row] = (matrix[row + 8] * vector[2] + matrix[row + 12] * vector[3]) +
                      (matrix[row] * vector[0] + matrix[row + 4] * vector[1]);
    }
    return result;
}

std::optional<FireballWarningArrow> layout_arrow(const FireballWarningEntity& entity,
                                               const FireballWarningCamera& camera,
                                               const OpenDripJvmHudFireballWarningV1& settings,
                                               float width, float height, float pulse) {
    std::array<double, 4> relative{0.0, 0.0, 0.0, 1.0};
    for (std::size_t axis = 0; axis < entity.position.size(); ++axis) {
        // Interpolate the bounds minimum before adding the half extent to preserve far-plane rounding.
        const double minimum_offset = entity.bounds_min[axis] - entity.position[axis];
        const double current_minimum = entity.position[axis] + minimum_offset;
        const double previous_minimum = entity.previous[axis] + minimum_offset;
        const double minimum = previous_minimum + (current_minimum - previous_minimum) * camera.partial;
        const double half_extent = (entity.bounds_max[axis] - entity.bounds_min[axis]) * 0.5;
        relative[axis] = (minimum + half_extent) - camera.position[axis];
    }
    const auto clip = transform(camera.projection, transform(camera.model_view, relative));
    if (clip[3] == 0.0 || !std::isfinite(clip[3])) {
        return std::nullopt;
    }
    const double screen_x = (clip[0] / clip[3] * 0.5 + 0.5) * width;
    const double screen_y = (clip[1] / clip[3] * 0.5 + 0.5) * height;
    const double depth = clip[2] / clip[3] * 0.5 + 0.5;
    const float center_x = width * 0.5f;
    const float center_y = height * 0.5f;
    float x = static_cast<float>(screen_x);
    float y = height - static_cast<float>(screen_y);
    float dx = x - center_x;
    float dy = y - center_y;
    const float length = std::sqrt(dx * dx + dy * dy);
    if (!(length > 0.0f) || !std::isfinite(length) || !std::isfinite(depth)) {
        return std::nullopt;
    }
    const float direction = (depth > 1.0 ? -1.0f : 1.0f) / length;
    dx *= direction;
    dy *= direction;

    const bool centered = settings.mode == 1;
    if (centered) {
        const float scale = settings.distance_adjustment * 0.5f + 0.5f;
        x = center_x + (dx * 50.0f) * scale;
        y = center_y + (dy * 50.0f) * scale;
    } else if (screen_x < 10.0 || screen_x > width - 10.0f ||
               screen_y < 12.0 || screen_y > height - 12.0f || depth >= 1.0) {
        const float reach = std::max(width, height) * 0.5f;
        const float candidate_x = center_x + dx * reach;
        const float candidate_y = center_y + dy * reach;
        x = candidate_x > width - 10.0f ? width - 10.0f : std::max(candidate_x, 10.0f);
        y = candidate_y > height - 12.0f ? height - 12.0f : std::max(candidate_y, 12.0f);
    }

    constexpr float degrees = 57.29577951308232f;
    const float rotation = (std::atan2(dy, dx) * degrees + 90.0f) + 180.0f;
    const float scale = (1.0f + settings.scale_adjustment) * 0.5f;
    return FireballWarningArrow{x, y, (centered ? 8.0f : 10.0f) * scale, (centered ? 10.0f : 12.0f) * scale,
                                rotation, settings.red * pulse, settings.green * pulse, settings.blue * pulse,
                                centered ? 0.75f : 1.0f};
}

}

FireballWarningLayout layout_fireball_warning(const FireballWarning& warning, float width, float height,
                                             uint64_t now_ms) {
    FireballWarningLayout layout;
    if (!warning.settings.enabled || !warning.camera || !(width > 0.0f) || !(height > 0.0f)) {
        return layout;
    }
    layout.pulse = hud_sine_wave(now_ms, 500.0) * 0.7f + 0.3f;
    for (const auto& entity : warning.entities) {
        if (!fireball_approaching(entity, *warning.camera)) {
            continue;
        }
        layout.active = true;
        if (warning.camera->has_projection && (warning.settings.mode == 0 || warning.settings.mode == 1)) {
            if (const auto arrow = layout_arrow(entity, *warning.camera, warning.settings, width, height,
                                                layout.pulse)) {
                layout.arrows.push_back(*arrow);
            }
        }
    }
    return layout;
}

}
