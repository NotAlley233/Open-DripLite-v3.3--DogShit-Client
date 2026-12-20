#pragma once

#include <cstdint>
#include <optional>

namespace opendrip {

// The registry IDs correspond to 1.8.9 and 1.21.4. Zero denotes a glyph miss.
std::uint8_t fixed_player_tag_held_glyph(bool modern, int id) noexcept;
std::uint32_t player_tag_sword_color(bool modern, int id) noexcept;
std::uint32_t player_tag_tool_color(float speed) noexcept;
bool is_player_tag_wool(bool modern, int id) noexcept;

// Absent metadata colors fall through to the block's map color.
std::optional<std::uint32_t> player_tag_wool_metadata_color(int metadata) noexcept;

}
