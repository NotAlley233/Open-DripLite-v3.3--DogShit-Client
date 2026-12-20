#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace opendrip {

struct PlayerTagNameParts {
    std::string_view prefix, suffix;
};

PlayerTagNameParts split_player_tag_name(std::string_view display, std::string_view name) noexcept;

struct PlayerTagWords {
    std::string_view display_name, prefix, name, suffix, health, distance;
    std::optional<std::string_view> score;
    float display_width, prefix_width, name_width, suffix_width;
    float health_width, score_width, distance_width;
};

struct PlayerTagRecord {
    PlayerTagWords words;
    std::array<double, 3> position, previous_position;
    double distance_squared, range_squared;
    float health, maximum_health, height;
    bool ready, sneaking, scoreboard, excluded, teammate, roster, associated, invisible;
};

struct PlayerTagSettings {
    bool enabled, show_invisible, exclusions_enabled, hide_excluded;
    bool legacy_host_text, show_health, show_distance, custom_color, fixed_scale;
    std::int32_t range_limit, version;
    std::array<float, 3> name_color, roster_color, teammate_color, associated_color;
    bool roster_override, teammate_override;
};

inline constexpr float player_tag_font_size = 8.0f;

struct PlayerTagLine {
    std::string_view text;
    std::array<double, 3> position, previous_position;
    std::array<double, 2> offset;
    std::uint32_t argb;
    float height;
    bool scoreboard, sneaking, fixed_scale;
};

// The batch borrows the published record strings until it is consumed.
std::vector<PlayerTagLine> layout_player_tag_text(
    const std::vector<PlayerTagRecord>& records, const PlayerTagSettings& settings);

void append_player_tag_text(std::vector<PlayerTagLine>& lines, const PlayerTagRecord& record,
                            const PlayerTagSettings& settings);

void append_player_tag_immediate_text(std::vector<PlayerTagLine>& lines, const PlayerTagRecord& record,
                                      const PlayerTagSettings& settings, bool host_text);

}
