#include "name_tags_equipment.hpp"

#include "hud_font_metrics.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace opendrip {

std::array<char, 6> format_player_equipment_annotation(std::uint8_t template_index, std::int32_t level) noexcept {
    // Module 29 +0x138/+0x148/+0x158/+0x1a8/+0x188/+0x198/+0x168/+0x178:
    // Protection, Sharpness, Fire Aspect, Knockback, Power, Punch, Flame, Unbreaking.
    constexpr std::array<std::string_view, 8> prefixes{"P", "S", "F", "K", "Po", "Pu", "F", "U"};
    if (template_index >= prefixes.size() || level <= 0) {
        return {};
    }
    const auto prefix = prefixes[template_index];
    std::array<char, 6> text{};
    std::copy(prefix.begin(), prefix.end(), text.begin());
    const auto number = std::to_chars(text.data() + prefix.size(), text.data() + text.size() - 1, level);
    return number.ec == std::errc{} ? text : std::array<char, 6>{};
}

namespace {

constexpr float icon_width = (player_tag_equipment_size / 12.0f) * 16.0f;
constexpr float icon_depth_bias = 0.006f;
constexpr float held_gap = 5.0f;
constexpr float max_held_gap = 10.0f;
constexpr auto flat_held_icons = UINT64_C(0x68c00400024);

float rounded_text_width(const PlayerTagWords& words, const PlayerTagSettings& settings) noexcept {
    float width = words.display_width;
    if (settings.show_health) {
        if (words.score) {
            width += words.score_width;
            width += 2.0f;
        }
        width += words.health_width;
        width += 2.0f;
    }
    if (settings.show_distance) {
        width += 2.0f;
        width += words.distance_width;
    }
    return std::ceil(width);
}

bool allows_equipment(const PlayerTagRecord& record, const PlayerTagSettings& settings) noexcept {
    const auto limit = static_cast<std::uint32_t>(settings.range_limit);
    const std::uint32_t wrapped = limit * limit;
    std::int32_t limit_squared;
    std::memcpy(&limit_squared, &wrapped, sizeof(limit_squared));
    return settings.enabled && record.ready &&
           !(limit != 0 && record.range_squared > limit_squared) &&
           (settings.show_invisible || !record.invisible) &&
           !(settings.exclusions_enabled && settings.hide_excluded && record.excluded);
}

PlayerTagEquipmentPlacement placement(const PlayerTagRecord& record, const PlayerTagSettings& settings,
                                      float x, float y) noexcept {
    return {record.position, record.previous_position, {x, y}, record.height,
            record.scoreboard, record.sneaking, settings.fixed_scale};
}

void append_annotations(std::vector<PlayerTagEquipmentCommand>& commands, const PlayerTagEquipmentItem& item,
                        const PlayerTagRecord& record, const PlayerTagSettings& tag_settings,
                        const PlayerTagEquipmentSettings& settings, bool held, float x, float y, float step) {
    if (!settings.show_annotations || item.positive_levels <= 0) {
        return;
    }
    unsigned drawn = 0;
    float vertical_offset = 0.0f;
    for (std::uint8_t index = 0; index < item.levels.size() && drawn < 2; ++index) {
        const bool supported = held ? index != 0 : index == 0 || index == 7;
        if (supported && settings.annotation_templates[index] && item.levels[index] > 0) {
            commands.emplace_back(PlayerTagEquipmentAnnotation{
                placement(record, tag_settings, x, y + vertical_offset), index, item.levels[index],
                tag_settings.version >= 37,
            });
            vertical_offset += step;
            ++drawn;
        }
    }
}

std::array<float, 4> rgba(std::uint32_t argb) noexcept {
    return {static_cast<float>((argb >> 16) & 0xffu) / 255.0f,
            static_cast<float>((argb >> 8) & 0xffu) / 255.0f,
            static_cast<float>(argb & 0xffu) / 255.0f,
            static_cast<float>(argb >> 24) / 255.0f};
}

std::array<float, 4> glyph_anchor(const std::array<double, 3>& xyz) noexcept {
    return {static_cast<float>(xyz[0]), static_cast<float>(xyz[1]), static_cast<float>(xyz[2]), 1.0f};
}

}

std::vector<PlayerTagEquipmentCommand> layout_player_tag_equipment(
    const PlayerTagRecord& record, const PlayerTagSettings& tag_settings,
    const PlayerTagEquipment& equipment, const PlayerTagEquipmentSettings& settings) {
    std::vector<PlayerTagEquipmentCommand> commands;
    if (!allows_equipment(record, tag_settings) || (!settings.show_armor && !settings.show_held)) {
        return commands;
    }

    float armor_width = 0.0f;
    if (settings.show_armor) {
        for (const auto& item : equipment.armor) {
            armor_width += item ? icon_width : -0.0f;
        }
    }
    const bool has_held = settings.show_held && equipment.held.has_value();
    float held_width = has_held ? icon_width : 0.0f;
    if (has_held && armor_width > 0.0f) {
        held_width = held_gap + icon_width;
    }
    float row_width = armor_width + held_width;
    float gap = held_gap;
    const float text_width = rounded_text_width(record.words, tag_settings);
    if (text_width > row_width) {
        const float unpadded_held_width = -held_gap + held_width;
        if (has_held) {
            const float space = (text_width - armor_width) - unpadded_held_width;
            gap = std::min(max_held_gap, space);
            held_width = unpadded_held_width + gap;
        }
        row_width = std::min(armor_width + held_width, text_width);
    }

    float x = row_width * -0.5f + -0.5f;
    const float y = -2.5f - (hud_text_line_height(player_tag_equipment_size) + 2.5f);
    const float annotation_step = hud_text_line_height(player_tag_annotation_size) + -1.0f;
    if (has_held) {
        const auto& item = *equipment.held;
        const bool outline = item.glyph > 0x2a || (flat_held_icons & (UINT64_C(1) << item.glyph)) == 0;
        const bool glint = item.glyph == 0x23 || item.glyph == 0x29 || item.positive_levels > 0;
        commands.emplace_back(PlayerTagEquipmentIcon{
            placement(record, tag_settings, x, y), item.argb, item.glyph, outline, glint,
        });
        append_annotations(commands, item, record, tag_settings, settings, true, x, y, annotation_step);
        x += gap + icon_width;
    }

    if (settings.show_armor) {
        for (const auto& item : equipment.armor) {
            if (item) {
                commands.emplace_back(PlayerTagEquipmentIcon{
                    placement(record, tag_settings, x, y), item->argb, item->glyph, true, item->positive_levels > 0,
                });
                append_annotations(commands, *item, record, tag_settings, settings, false, x, y, annotation_step);
                x += icon_width;
            }
        }
    }
    return commands;
}

static_assert(sizeof(PlayerTagEquipmentGlyph) == 112);
static_assert(offsetof(PlayerTagEquipmentGlyph, glyph_y_offset) == 0x2c);
static_assert(offsetof(PlayerTagEquipmentGlyph, style) == 0x48);
static_assert(offsetof(PlayerTagEquipmentGlyph, glint) == 0x4c);
static_assert(offsetof(PlayerTagEquipmentGlyph, fixed_scale) == 0x64);

PlayerTagEquipmentGlyphBatch pack_player_tag_equipment_icon(const PlayerTagEquipmentIcon& icon) noexcept {
    PlayerTagEquipmentGlyphBatch batch;
    if (icon.glyph == 0) {
        return batch;
    }
    const auto& source = icon.placement;
    const auto glyph = static_cast<std::int32_t>(icon.glyph);
    const PlayerTagEquipmentGlyph base{
        glyph_anchor(source.position), glyph_anchor(source.previous_position),
        {static_cast<float>(source.offset[0]), static_cast<float>(source.offset[1])},
        0.0f, 0, rgba(icon.argb), player_tag_equipment_size, glyph < 128 ? glyph : glyph - 256,
        0, icon.glint ? 1.0f : 0.0f, 0, icon_depth_bias,
        source.scoreboard, source.height, source.sneaking, source.fixed_scale, {},
    };
    if (icon.outline) {
        auto outline = base;
        outline.glyph_x_offset = 0.75f;
        outline.glyph_y_offset = 1.0f;
        outline.rgba = {0.0f, 0.0f, 0.0f, base.rgba[3]};
        outline.glint = 0.0f;
        outline.depth_bias += 0.005f;
        batch.glyphs[batch.count++] = outline;
    }
    batch.glyphs[batch.count++] = base;
    return batch;
}

std::optional<PlayerTagEquipmentItem> make_player_tag_armor(
    unsigned slot, int material, std::uint32_t dye, std::int32_t level_0, std::int32_t level_34) noexcept {
    constexpr std::array<std::uint8_t, 4> regular_glyphs{0x15, 0x0b, 0x1d, 0x04};
    constexpr std::array<std::uint8_t, 4> dyed_glyphs{0x1a, 0x1c, 0x1b, 0x19};
    constexpr std::array<std::uint8_t, 4> white_glyphs{0x09, 0x08, 0x0a, 0x07};
    constexpr std::array<std::uint32_t, 7> colors{
        0xffa06540u, 0xffd0d0d0u, 0xffd8d8d8u, 0xfff1e52eu, 0xff00eabfu, 0xffd8d8d8u, 0xff542e49u,
    };
    if (slot >= regular_glyphs.size()) {
        return std::nullopt;
    }
    PlayerTagEquipmentItem item{regular_glyphs[slot], 0xffd8d8d8u};
    if (material == 0) {
        item.glyph = dyed_glyphs[slot];
        item.argb = dye != 0 ? dye | 0xff000000u : colors[0];
    } else if (material == 1) {
        item.glyph = white_glyphs[slot];
        item.argb = 0xffffffffu;
    } else if (material > 0 && static_cast<std::size_t>(material) < colors.size()) {
        item.argb = colors[material];
    }
    item.levels.front() = level_0;
    item.levels.back() = level_34;
    item.positive_levels = static_cast<int>(level_0 > 0) + static_cast<int>(level_34 > 0);
    return item;
}

}
