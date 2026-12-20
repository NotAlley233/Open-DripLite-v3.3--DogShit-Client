#include "name_tags.hpp"

#include <cmath>
#include <cstring>

namespace opendrip {
namespace {

constexpr std::uint32_t opaque = 0xff000000u;
constexpr std::uint32_t white = 0xffffffffu;
constexpr float fragment_gap = 2.0f;

std::uint32_t truncate_channel(float value) noexcept {
    if (!(value >= -0x1p63f && value < 0x1p63f)) {
        return 0;
    }
    return static_cast<std::uint32_t>(static_cast<std::int64_t>(value));
}

std::uint32_t name_color(const PlayerTagRecord& record, const PlayerTagSettings& settings) noexcept {
    const auto* color = &settings.name_color;
    if (record.roster && settings.roster_override) {
        color = &settings.roster_color;
    } else if (record.teammate && settings.teammate_override) {
        color = &settings.teammate_color;
    } else if (record.associated) {
        color = &settings.associated_color;
    }
    const auto [red, green, blue] = *color;
    return opaque | (truncate_channel(red * 255.0f) << 16) |
           ((truncate_channel(green * 255.0f) << 8) & 0xffffu) |
           (truncate_channel(blue * 255.0f) & 0xffu);
}

std::uint32_t distance_color(double squared) noexcept {
    // MINSD and MAXSD keep their second input for an unordered comparison.
    const double lower = squared <= 225.0 ? 225.0 : squared;
    const double bounded = lower >= 900.0 ? 900.0 : lower;
    const float hue = static_cast<float>(((bounded - 225.0) * 120.0) / 675.0);
    const float sector = hue / 60.0f;
    const float mix = 1.0f - std::abs(sector - 2.0f * std::floor(0.5f * sector) - 1.0f);
    if (hue < 60.0f) {
        return opaque | 0xff0000u | (truncate_channel(mix * 255.0f) << 8);
    }
    if (hue < 120.0f) {
        return opaque | (truncate_channel(mix * 255.0f) << 16) | 0xff00u;
    }
    return std::isnan(hue) ? opaque | 0xff0000u : opaque | 0xff00u;
}

void append_lines(std::vector<PlayerTagLine>& lines, const PlayerTagRecord& record,
                  const PlayerTagSettings& settings, float score_adjustment, float y_offset) {
    const auto& words = record.words;
    float width = words.display_width;
    if (settings.show_health) {
        if (words.score) {
            width += words.score_width;
            width += fragment_gap;
        }
        width += words.health_width;
        width += fragment_gap;
    }
    if (settings.show_distance) {
        width += fragment_gap;
        width += words.distance_width;
    }
    float x = -0.5f * std::ceil(width);
    const auto append = [&](std::string_view text, float left, std::uint32_t argb) {
        lines.push_back({text, record.position, record.previous_position, {left, y_offset}, argb,
                         record.height, record.scoreboard, record.sneaking, settings.fixed_scale});
    };

    if (settings.show_health) {
        const float ratio = record.health / record.maximum_health;
        const auto red = truncate_channel((1.0f - ratio) * 255.0f);
        const auto green = truncate_channel(ratio * 255.0f);
        append(words.health, x, opaque | (red << 16) | ((green << 8) & 0xffffu));
        x += words.health_width;
        x += fragment_gap;
        if (words.score) {
            x += score_adjustment;
            append(*words.score, x, 0xffffcd00u);
            x += words.score_width;
            x += fragment_gap;
        }
    }

    float display_width = words.display_width;
    if (settings.custom_color) {
        display_width = words.name_width + words.prefix_width;
        display_width += words.suffix_width;
        append(words.prefix, x, white);
        const float name_x = words.prefix_width + x;
        append(words.name, name_x, name_color(record, settings));
        append(words.suffix, name_x + words.name_width, white);
    } else {
        append(words.display_name, x, white);
    }

    if (settings.show_distance) {
        x += display_width;
        x += fragment_gap;
        append(words.distance, x, distance_color(record.distance_squared));
    }
}

}

PlayerTagNameParts split_player_tag_name(std::string_view display, std::string_view name) noexcept {
    if (name.empty()) {
        return {};
    }
    std::size_t matched = 0;
    for (std::size_t index = 0; index < display.size(); ++index) {
        if (display[index] == name[matched] && ++matched == name.size()) {
            const auto end = index + 1;
            return {display.substr(0, end - name.size()), display.substr(end)};
        }
    }
    return {};
}

std::vector<PlayerTagLine> layout_player_tag_text(
    const std::vector<PlayerTagRecord>& records, const PlayerTagSettings& settings) {
    std::vector<PlayerTagLine> lines;
    for (const auto& record : records) {
        append_player_tag_text(lines, record, settings);
    }
    return lines;
}

void append_player_tag_text(std::vector<PlayerTagLine>& lines, const PlayerTagRecord& record,
                            const PlayerTagSettings& settings) {
    if (!settings.enabled || (settings.legacy_host_text && settings.version < 37)) {
        return;
    }
    const auto limit = static_cast<std::uint32_t>(settings.range_limit);
    const std::uint32_t wrapped = limit * limit;
    std::int32_t limit_squared;
    std::memcpy(&limit_squared, &wrapped, sizeof(limit_squared));
    if (!record.ready || (limit != 0 && record.range_squared > limit_squared) ||
        (!settings.show_invisible && record.invisible) ||
        (settings.exclusions_enabled && settings.hide_excluded && record.excluded)) {
        return;
    }
    append_lines(lines, record, settings, -1.5f, -2.f);
}

void append_player_tag_immediate_text(std::vector<PlayerTagLine>& lines, const PlayerTagRecord& record,
                                      const PlayerTagSettings& settings, bool host_text) {
    append_lines(lines, record, settings, -1.f, host_text ? 0.f : -2.f);
}

}
