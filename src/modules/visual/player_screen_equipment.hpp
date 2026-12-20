#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace opendrip {

struct FireballWarningCamera;
struct PlayerSkeletonRecord;
struct PlayerTagEquipment;

struct PlayerScreenBoxSettings {
    int mode = 0;
    float outline_width = 1.0f;
    std::optional<std::array<float, 3>> fixed_rgb;
    std::optional<std::array<float, 3>> roster_rgb;
    std::optional<std::array<float, 3>> teammate_rgb;
    std::array<float, 3> associated_rgb{};
};

struct PlayerScreenEquipmentSettings {
    std::int32_t distance_limit = 0;
    bool show_invisible = false;
    bool show_armor = false;
    bool show_held = false;
    bool show_annotations = false;
    bool show_health_bar = false;
    std::array<bool, 8> annotation_templates{true, true, true, true, true, true, true, true};
    float health_rounding = 0.0f;
    std::optional<PlayerScreenBoxSettings> box = std::nullopt;
};

struct PlayerScreenEquipmentIcon {
    float x, y, size;
    std::uint32_t argb;
    std::uint8_t glyph;
    bool glint;
};

struct PlayerScreenEquipmentAnnotation {
    float x, y, size;
    std::uint32_t argb;
    std::uint8_t template_index;
    std::int32_t level;
};

struct PlayerScreenRect {
    float x, y, width, height;
    // Raw rectangle arguments before the renderer scales corners and outline width.
    std::array<float, 4> radii;
    std::array<float, 4> fill;
    std::array<float, 4> outline;
    float outline_width;
};

struct PlayerScreenEquipmentLayout {
    std::vector<PlayerScreenEquipmentIcon> icons;
    std::vector<PlayerScreenEquipmentAnnotation> annotations;
    bool annotation_style_set = false;
    bool submitted_icon = false;
    std::vector<PlayerScreenRect> rectangles;
};

// Accepts drawable dimensions. Positions and sizes use the HUD's half-size viewport.
std::optional<PlayerScreenEquipmentLayout> layout_player_screen_equipment(
    const PlayerSkeletonRecord& record, const PlayerTagEquipment& equipment,
    const FireballWarningCamera& camera, const PlayerScreenEquipmentSettings& settings,
    int version, float width, float height);

}
