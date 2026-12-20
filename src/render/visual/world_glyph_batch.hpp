#pragma once

#include "../../modules/visual/item_esp_labels.hpp"
#include "../../modules/visual/name_tags_equipment.hpp"

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace opendrip {

enum class HudTextColorCodes;

inline constexpr int world_glyph_base_size = 128;

struct WorldTextGlyph {
    PlayerTagEquipmentPlacement placement;
    std::array<float, 3> rgb;
    float pen, scale, alpha;
    std::uint8_t symbol, style;
    bool linear_filter;
};

class WorldGlyphBatch {
public:
    void append(const DroppedItemLabel& label);
    void append(const PlayerTagLine& line, HudTextColorCodes color_codes);
    void append(const PlayerTagEquipmentCommand& command);
    void sort();
    // Keep vector storage between publish passes, as the native font queues do.
    void clear() noexcept {
        text_.clear();
        icons_.clear();
    }

    bool empty() const noexcept { return text_.empty() && icons_.empty(); }
    const std::vector<WorldTextGlyph>& text() const noexcept { return text_; }
    const std::vector<PlayerTagEquipmentGlyph>& icons() const noexcept { return icons_; }

private:
    void append_text(PlayerTagEquipmentPlacement placement, std::string_view text,
                     std::uint32_t argb, float size, std::uint8_t style, HudTextColorCodes color_codes,
                     bool linear_filter = true);
    void append_icon(const PlayerTagEquipmentIcon& icon);
    void append_annotation(const PlayerTagEquipmentAnnotation& annotation);

    std::vector<WorldTextGlyph> text_;
    std::vector<PlayerTagEquipmentGlyph> icons_;
};

}
