#include "player_screen_equipment.hpp"

#include "fireballs_warning.hpp"
#include "hud_font_metrics.hpp"
#include "name_tags_equipment.hpp"
#include "player_esp_boxes.hpp"
#include "player_esp_skeleton.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace opendrip {
namespace {

using Point = std::array<double, 4>;
constexpr std::array<float, 4> black{0.0f, 0.0f, 0.0f, 1.0f};

Point transform(const FireballWarningMatrix& matrix, const Point& point) {
    Point result;
    for (std::size_t row = 0; row < result.size(); ++row) {
        result[row] = (matrix[row] * point[0] + matrix[row + 4] * point[1]) +
                      (matrix[row + 8] * point[2] + matrix[row + 12] * point[3]);
    }
    return result;
}

struct Bounds {
    float left, top, right, bottom;
};

std::optional<Bounds> project_player(const PlayerSkeletonRecord& record, const FireballWarningCamera& camera,
                                     int version, float width, float height) {
    std::array<double, 3> position;
    for (std::size_t axis = 0; axis < position.size(); ++axis) {
        const double previous = record.previous_position[axis];
        position[axis] = (record.position[axis] - previous) * camera.partial + previous;
    }
    if (version >= 26) {
        position[1] -= camera.eye_height;
    }
    if (record.sneaking) {
        position[1] -= version >= 17 ? 0.25 : 0.125;
    }

    constexpr double maximum = std::numeric_limits<float>::max();
    double left = maximum, top = maximum, right = -maximum, bottom = -maximum;
    bool any_inside = false;
    for (double dy : {2.0, 0.0}) {
        for (double dz : {-0.5, 0.5}) {
            for (double dx : {-0.5, 0.5}) {
                const Point corner{position[0] + dx, position[1] + dy, position[2] + dz, 1.0};
                const auto clip = transform(camera.projection, transform(camera.model_view, corner));
                const double depth = (clip[2] / clip[3]) * 0.5 + 0.5;
                const double x = (clip[0] / clip[3] * 0.5 + 0.5) * width;
                const double y = (clip[1] / clip[3] * 0.5 + 0.5) * height;
                if (!(depth < 1.0) || !std::isfinite(x) || !std::isfinite(y)) {
                    return std::nullopt;
                }
                any_inside |= x >= 0.0 && x <= width && y >= 0.0 && y <= height;
                left = std::min(left, x);
                right = std::max(right, x);
                const double flipped_y = height - y;
                top = std::min(top, flipped_y);
                bottom = std::max(bottom, flipped_y);
            }
        }
    }
    if (!any_inside || left < -maximum || top < -maximum || right > maximum || bottom > maximum) {
        return std::nullopt;
    }
    return Bounds{static_cast<float>(left), static_cast<float>(top), static_cast<float>(right),
                  static_cast<float>(bottom)};
}

void append_box(std::vector<PlayerScreenRect>& rectangles, const PlayerSkeletonRecord& record,
                const PlayerScreenBoxSettings& settings, const Bounds& bounds, float rounding) {
    const float width = bounds.right - bounds.left;
    const float height = bounds.bottom - bounds.top;
    const float size = width / 10.0f;
    const float outline_scale = std::clamp(size, 1.0f, 2.0f);
    const float scaled_outline = outline_scale * settings.outline_width;
    const float outline_width = scaled_outline + scaled_outline;
    const float radius = (rounding + rounding) * std::min(size, 10.0f);
    const std::array<float, 4> radii{radius, radius, radius, radius};
    const auto& base_rgb = settings.fixed_rgb ? *settings.fixed_rgb : record.dynamic_rgb;
    const auto& [red, green, blue] = select_player_box_rgb(record, base_rgb, settings.associated_rgb,
                                                          settings.roster_rgb, settings.teammate_rgb);
    if (settings.mode == 0) {
        rectangles.push_back({bounds.left, bounds.top, width, height, radii,
                              {red, green, blue, 0.5f}, black, outline_width});
        return;
    }

    const float expansion = settings.outline_width;
    const float added_size = expansion + expansion;
    const float outer_radius = radius + 1.0f;
    rectangles.push_back({bounds.left - expansion, bounds.top - expansion,
                          added_size + width, added_size + height,
                          {outer_radius, outer_radius, outer_radius, outer_radius},
                          {red, green, blue, 0.0f}, {red, green, blue, 1.0f}, outline_width + expansion});
    rectangles.push_back({bounds.left, bounds.top, width, height, radii, {}, black, outline_scale});
}

void append_health_bar(std::vector<PlayerScreenRect>& rectangles, const PlayerHealth& health,
                       const Bounds& bounds, float gap, float rounding) {
    const float x = bounds.left - gap;
    const float width = std::clamp(((bounds.right - gap) - x) / 10.0f, 2.5f, 5.0f);
    const float height = bounds.bottom - bounds.top;
    const float radius = (rounding + rounding) * (width * 0.25f);
    std::array<float, 4> health_radii{radius, radius, radius, radius};

    // Segment lengths divide by the inverse ratios. Color uses the forward health ratio.
    const float inverse_absorption = health.absorption != 0.0f ? health.maximum / health.absorption : 0.0f;
    const float absorption_height = inverse_absorption != 0.0f ? height / inverse_absorption : 0.0f;
    const float inverse_health = health.current != 0.0f ? health.maximum / health.current : 0.0f;
    const float health_height = inverse_health != 0.0f ? height / inverse_health - absorption_height : 0.0f;
    const bool full = inverse_health == 1.0f;
    if (!full) {
        rectangles.push_back({x, bounds.top, width, height, health_radii, black, black, 0.0f});
    }
    if (health.absorption != 0.0f) {
        auto absorption_radii = health_radii;
        if (full) {
            absorption_radii[2] = absorption_radii[3] = 0.0f;
            health_radii[0] = health_radii[1] = 0.0f;
        }
        rectangles.push_back({x, bounds.top, width, absorption_height, absorption_radii,
                              {1.0f, 0.75f, 0.0f, 1.0f}, black, 1.0f});
    }
    const float fraction = health.maximum != 0.0f ? health.current / health.maximum : 0.0f;
    rectangles.push_back({x, bounds.bottom - health_height, width, health_height, health_radii,
                          {1.0f - fraction, fraction, 0.0f, 1.0f}, black, 1.0f});
}

void append_item(PlayerScreenEquipmentLayout& layout, const PlayerTagEquipmentItem& item,
                 const PlayerScreenEquipmentSettings& settings, bool held,
                 float x, float y, float icon_size, float annotation_size, float annotation_step) {
    layout.submitted_icon = true;
    if (item.glyph != 0) {
        const bool glint = item.positive_levels > 0 || (held && (item.glyph == 0x23 || item.glyph == 0x29));
        layout.icons.push_back({x, y, icon_size, item.argb, item.glyph, glint});
    }
    if (!settings.show_annotations || item.positive_levels <= 0) {
        return;
    }
    layout.annotation_style_set = true;
    int lines = 0;
    float offset = 0.0f;
    for (std::uint8_t index = 0; index < item.levels.size() && lines < 2; ++index) {
        const bool allowed = held ? index != 0 : (index == 0 || index == 7);
        if (allowed && settings.annotation_templates[index] && item.levels[index] > 0) {
            layout.annotations.push_back({x, y + offset, annotation_size, 0xffffffffu, index, item.levels[index]});
            offset += annotation_step;
            ++lines;
        }
    }
}

}

std::optional<PlayerScreenEquipmentLayout> layout_player_screen_equipment(
    const PlayerSkeletonRecord& record, const PlayerTagEquipment& equipment,
    const FireballWarningCamera& camera, const PlayerScreenEquipmentSettings& settings,
    int version, float width, float height) {
    width *= 0.5f;
    height *= 0.5f;
    const bool show_box = settings.box && (settings.box->mode == 0 || settings.box->mode == 1);
    if ((!settings.show_armor && !settings.show_held && !settings.show_health_bar && !show_box) || !camera.has_projection ||
        !(width > 0.0f && height > 0.0f) || !std::isfinite(width) || !std::isfinite(height) ||
        (!settings.show_invisible && record.invisible)) {
        return std::nullopt;
    }
    const auto [x, y, z] = record.position;
    const double scaled_distance = ((y * y + x * x) + z * z) * 0.0625;
    if (settings.distance_limit && scaled_distance > player_box_range_squared(settings.distance_limit)) {
        return std::nullopt;
    }
    const auto bounds = project_player(record, camera, version, width, height);
    if (!bounds) {
        return std::nullopt;
    }

    const float gap = std::clamp((bounds->right - bounds->left) / 10.0f, 2.0f, 6.5f) + 2.5f;
    const float height_fraction = (bounds->bottom - bounds->top) / height;
    const float log_input = std::min(height_fraction + height_fraction, 1.0f) * 1.7182817459106445f + 1.0f;
    const float scale = static_cast<float>(std::log(static_cast<double>(log_input)));
    const float icon_size = 20.0f * scale;
    const float annotation_size = 10.0f * scale;
    const float icon_width = (icon_size / 12.0f) * 16.0f;
    const float annotation_step = hud_text_line_height(annotation_size) - 1.0f;
    const float first_y = gap * 0.5f + bounds->top;

    PlayerScreenEquipmentLayout layout;
    if (show_box) {
        append_box(layout.rectangles, record, *settings.box, *bounds, settings.health_rounding);
    }
    if (settings.show_health_bar && record.health) {
        append_health_bar(layout.rectangles, *record.health, *bounds, gap, settings.health_rounding);
    }
    if (settings.show_held && equipment.held) {
        const float left = settings.show_health_bar ? bounds->left - gap : bounds->left;
        append_item(layout, *equipment.held, settings, true, left - (gap + icon_width), first_y,
                    icon_size, annotation_size, annotation_step);
    }
    if (settings.show_armor) {
        const float armor_x = (gap + gap) + (bounds->right - gap);
        const float step = icon_width + 1.0f;
        float offset = 0.0f;
        for (const auto& item : equipment.armor) {
            if (item) {
                append_item(layout, *item, settings, false, armor_x, first_y + offset,
                            icon_size, annotation_size, annotation_step);
                offset += step;
            }
        }
    }
    return layout;
}

}
