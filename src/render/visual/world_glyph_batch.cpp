#include "world_glyph_batch.hpp"

#include "world_glyph_sort.hpp"
#include "../../modules/visual/hud_font_metrics.hpp"

namespace opendrip {
namespace {

constexpr std::size_t text_capacity = 10001;
constexpr std::size_t icon_limit = 9999;
constexpr std::uint8_t plain_style = 0;
constexpr std::uint8_t shadow_style = 2;

float color_channel(std::uint32_t argb, unsigned shift) {
    return static_cast<float>((argb >> shift) & 0xffu) / 255.f;
}

}

void WorldGlyphBatch::append(const DroppedItemLabel& label) {
    const PlayerTagEquipmentPlacement placement{
        label.position, label.previous_position, label.offset, 0.f, false, false, true,
    };
    append_text(placement, {label.text.data(), label.text.size()}, label.argb, dropped_item_label_size, shadow_style,
                HudTextColorCodes::section_and_rgb);
}

void WorldGlyphBatch::append(const PlayerTagLine& line, HudTextColorCodes color_codes) {
    const PlayerTagEquipmentPlacement placement{
        line.position, line.previous_position, line.offset, line.height, line.scoreboard, line.sneaking, line.fixed_scale,
    };
    append_text(placement, line.text, line.argb, player_tag_font_size, plain_style, color_codes);
}

void WorldGlyphBatch::append(const PlayerTagEquipmentCommand& command) {
    if (const auto* icon = std::get_if<PlayerTagEquipmentIcon>(&command)) {
        append_icon(*icon);
    } else {
        append_annotation(std::get<PlayerTagEquipmentAnnotation>(command));
    }
}

void WorldGlyphBatch::append_text(PlayerTagEquipmentPlacement placement, std::string_view text,
                                  std::uint32_t argb, float size, std::uint8_t style, HudTextColorCodes color_codes,
                                  bool linear_filter) {
    std::array<float, 3> rgb{color_channel(argb, 16), color_channel(argb, 8), color_channel(argb, 0)};
    HudFormattedTextRun run(text, world_glyph_base_size, rgb, color_codes);
    const float scale = size / world_glyph_base_size;
    const float alpha = color_channel(argb, 24);
    std::uint8_t symbol = 0;
    float pen = 0.f;
    while (text_.size() < text_capacity && run.next(symbol, pen, rgb)) {
        text_.push_back({placement, rgb, pen, scale, run.has_color_override() ? 1.f : alpha,
                         symbol, style, linear_filter});
    }
}

void WorldGlyphBatch::append_icon(const PlayerTagEquipmentIcon& icon) {
    if (icons_.size() > icon_limit) {
        return;
    }
    const auto batch = pack_player_tag_equipment_icon(icon);
    icons_.insert(icons_.end(), batch.glyphs.begin(), batch.glyphs.begin() + batch.count);
}

void WorldGlyphBatch::append_annotation(const PlayerTagEquipmentAnnotation& annotation) {
    const auto text = format_player_equipment_annotation(annotation.template_index, annotation.level);
    append_text(annotation.placement, text.data(), player_tag_annotation_color,
                player_tag_annotation_size, shadow_style, HudTextColorCodes::section_and_rgb, false);
}

void WorldGlyphBatch::sort() {
    sort_world_glyphs(text_.data(), text_.size());
    sort_world_glyphs(icons_.data(), icons_.size());
}

}
