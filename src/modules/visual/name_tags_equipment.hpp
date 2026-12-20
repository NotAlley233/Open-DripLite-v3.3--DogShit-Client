#pragma once

#include "name_tags.hpp"

#include <cstddef>
#include <variant>

namespace opendrip {

struct PlayerTagEquipmentItem {
    std::uint8_t glyph{};
    std::uint32_t argb{};
    std::array<std::int32_t, 8> levels{};
    std::int32_t positive_levels{};
};

struct PlayerTagEquipment {
    // In record order, from the host's armor index 3 down to 0.
    std::array<std::optional<PlayerTagEquipmentItem>, 4> armor{};
    std::optional<PlayerTagEquipmentItem> held;
};

struct PlayerTagEquipmentSettings {
    bool show_armor{}, show_held{}, show_annotations{};
    std::array<bool, 8> annotation_templates{};
};

struct PlayerTagEquipmentPlacement {
    std::array<double, 3> position, previous_position;
    std::array<double, 2> offset;
    float height;
    bool scoreboard, sneaking, fixed_scale;
};

struct PlayerTagEquipmentIcon {
    PlayerTagEquipmentPlacement placement;
    std::uint32_t argb;
    std::uint8_t glyph;
    bool outline, glint;
};

struct PlayerTagEquipmentAnnotation {
    PlayerTagEquipmentPlacement placement;
    std::uint8_t template_index;
    std::int32_t level;
    bool version_style;
};

using PlayerTagEquipmentCommand = std::variant<PlayerTagEquipmentIcon, PlayerTagEquipmentAnnotation>;

inline constexpr float player_tag_equipment_size = 8.0f;
inline constexpr float player_tag_annotation_size = 3.5f;
inline constexpr std::uint32_t player_tag_annotation_color = 0xffffffffu;

// Glyph and annotation commands precede the ordinary text for the same record.
std::vector<PlayerTagEquipmentCommand> layout_player_tag_equipment(
    const PlayerTagRecord& record, const PlayerTagSettings& tag_settings,
    const PlayerTagEquipment& equipment, const PlayerTagEquipmentSettings& settings);

struct alignas(16) PlayerTagEquipmentGlyph {
    std::array<float, 4> position, previous_position;
    std::array<float, 2> offset;
    float glyph_x_offset, glyph_y_offset;
    std::array<float, 4> rgba;
    float size;
    std::int32_t glyph;
    std::uint32_t style;
    float glint;
    std::uint32_t linear_filter;
    float depth_bias;
    std::uint32_t scoreboard;
    float height;
    std::uint32_t sneaking, fixed_scale;
    std::array<std::uint32_t, 2> reserved;
};

struct PlayerTagEquipmentGlyphBatch {
    std::array<PlayerTagEquipmentGlyph, 2> glyphs{};
    std::size_t count{};
};

// Packs an accepted icon. The font queue owns its context and record-count checks.
PlayerTagEquipmentGlyphBatch pack_player_tag_equipment_icon(const PlayerTagEquipmentIcon& icon) noexcept;

std::array<char, 6> format_player_equipment_annotation(std::uint8_t template_index, std::int32_t level) noexcept;

// The armor bridge classifies the material before this step. The slot is in record order.
std::optional<PlayerTagEquipmentItem> make_player_tag_armor(
    unsigned slot, int material, std::uint32_t dye, std::int32_t level_0, std::int32_t level_34) noexcept;

}
