#include "modules/visual/hud_font_metrics.hpp"
#include "render/visual/world_glyph_batch.hpp"
#include "render/visual/world_glyph_distance.hpp"
#include "render/visual/world_glyph_glint.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>

namespace {

bool check_text() {
    using namespace opendrip;
    WorldGlyphBatch batch;
    batch.append(DroppedItemLabel{{}, {}, {}, {'7'}, 0xffffffffu});
    batch.append(PlayerTagEquipmentAnnotation{{}, 0, 2, false});

    std::string name(9995, 'X');
    const PlayerTagLine line{name, {1.5, 2.0, 3.0}, {}, {4.0, 5.0}, 0xffffffffu, 1.8f, true, true, true};
    batch.append(line, HudTextColorCodes::section_and_rgb);
    name[0] = 'Y';
    const auto& text = batch.text();
    if (text.size() != 9998 || text[0].symbol != '7' || text[1].symbol != 'P' || text[2].symbol != '2' ||
        !text[0].linear_filter || text[1].linear_filter || text[2].linear_filter || !text[3].linear_filter ||
        text[3].symbol != 'X' || text[3].placement.position != line.position ||
        text[3].placement.offset != std::array{4.0, 5.0} || !text[3].placement.sneaking || !text[3].placement.scoreboard) {
        return false;
    }
    batch.append(PlayerTagLine{"A\xc2\xa7" "c \tB", {}, {}, {}, 0x00ffffffu, 0.f, false, false, true},
                 HudTextColorCodes::section_and_rgb);
    batch.append(DroppedItemLabel{{}, {}, {}, {'9'}, 0xffffffffu});
    if (text.size() != 10001 || text[9998].symbol != 'A' || text[9998].alpha != 0.f ||
        text[9999].symbol != ' ' || text[9999].alpha != 1.f || text[10000].symbol != '?' || text[10000].alpha != 1.f) {
        return false;
    }
    batch.sort();
    return std::all_of(text.begin(), text.end() - 3, [](const auto& glyph) { return glyph.style == 0; }) &&
           std::all_of(text.end() - 3, text.end(), [](const auto& glyph) { return glyph.style == 2; });
}

bool check_tag_color_codes() {
    using namespace opendrip;
    const PlayerTagLine line{"{00CC55}A\xc2\xa7" "cV", {}, {}, {}, 0x80123456u, 0.f, false, false, true};
    WorldGlyphBatch literal_braces, rgb_codes;
    literal_braces.append(line, HudTextColorCodes::section);
    rgb_codes.append(line, HudTextColorCodes::section_and_rgb);
    const auto& literal = literal_braces.text();
    const auto& formatted = rgb_codes.text();
    return literal.size() == 10 && formatted.size() == 2 &&
           literal.front().symbol == '{' && literal[7].symbol == '}' &&
           literal[8].symbol == 'A' && literal[8].alpha == 128.f / 255.f &&
           formatted.front().symbol == 'A' && formatted.front().alpha == 1.f &&
           formatted.front().rgb == std::array{0.f, 204.f / 255.f, 85.f / 255.f} &&
           literal.back().symbol == 'V' && formatted.back().symbol == 'V' &&
           literal.back().rgb == std::array{0.95f, 0.31f, 0.31f} && formatted.back().rgb == literal.back().rgb;
}

bool check_icons() {
    using namespace opendrip;
    WorldGlyphBatch batch;
    PlayerTagEquipmentIcon icon{{}, 0xffffffffu, 0, false, false};
    batch.append(icon);
    if (!batch.empty()) {
        return false;
    }
    icon.glyph = 0x2a;
    for (int index = 0; index < 9999; ++index) {
        icon.placement.offset[0] = index;
        batch.append(icon);
    }
    icon.outline = true;
    icon.placement.offset[0] = 9999;
    batch.append(icon);
    icon.placement.offset[0] = 10000;
    batch.append(icon);
    batch.sort();
    const auto& icons = batch.icons();
    return icons.size() == 10001 && icons[0].offset[0] == 5000.f && icons[5000].offset[0] == 0.f &&
           icons[9999].offset[0] == 9999.f && icons[9999].glyph_x_offset == 0.75f &&
           icons[10000].offset[0] == 9999.f && icons[10000].glyph_x_offset == 0.f;
}

bool check_distance_field() {
    using opendrip::world_glyph_distance_field;
    using Pixels = std::vector<std::uint8_t>;
    const Pixels coverage{0, 0, 0, 127, 128, 0, 0, 0, 0};
    const Pixels signed_distance{119, 123, 119, 123, 132, 123, 119, 123, 119};
    Pixels row(31);
    row[15] = 255;
    const auto wide = world_glyph_distance_field(row, 31, 1);
    return world_glyph_distance_field(coverage, 3, 3) == signed_distance &&
           world_glyph_distance_field(coverage, 4, 3).empty() &&
           world_glyph_distance_field(Pixels(9, 127), 3, 3) == Pixels(9, 0) &&
           world_glyph_distance_field(Pixels(9, 128), 3, 3) == Pixels(9, 255) &&
           wide.size() == row.size() && wide.front() == 0 && wide.back() == 0 && wide[15] == 132;
}

bool check_glint_phases() {
    constexpr std::int64_t unix_epoch = 116'444'736'000'000'000;
    constexpr struct {
        std::int64_t offset;
        std::uint32_t time1, time2;
    } mirrors[] = {
        {0, 0, 0},
        {9'999, 0, 0},
        {10'000, 0x39aec33e, 0x39572e48},
        {29'999'999, 0x3f7fea28, 0x3f1d8cf3},
        {30'000'000, 0, 0x3f1d9a66},
        {48'729'999, 0x3f1fbe77, 0x3f7ff28d},
        {48'730'000, 0x3f1fd44f, 0},
        {-9'999, 0, 0},
        {-10'000, 0xb9aec33e, 0xb9572e48},
        {-29'999'999, 0xbf7fea28, 0xbf1d8cf3},
        {-30'000'000, 0, 0xbf1d9a66},
        {-48'729'999, 0xbf1fbe77, 0xbf7ff28d},
        {-48'730'000, 0xbf1fd44f, 0},
    };
    for (const auto& entry : mirrors) {
        const auto phases = opendrip::world_glyph_glint_phases(static_cast<std::uint64_t>(unix_epoch + entry.offset));
        std::uint32_t time1, time2;
        std::memcpy(&time1, &phases.time1, sizeof(time1));
        std::memcpy(&time2, &phases.time2, sizeof(time2));
        if (time1 != entry.time1 || time2 != entry.time2) {
            std::cerr << "World icon glint phase mismatch at FILETIME offset " << entry.offset << '\n';
            return false;
        }
    }
    return true;
}

bool check_glint_texture() {
    using namespace opendrip;
    static_assert(world_glyph_glint_width == 64 && world_glyph_glint_height == 64);
    static_assert(world_glyph_glint_pixels.size() == world_glyph_glint_width * world_glyph_glint_height * 4);
    const auto& pixels = world_glyph_glint_pixels;
    for (std::size_t y = 0; y < 64; ++y) {
        if (!std::equal(pixels.begin(), pixels.begin() + 64 * 4, pixels.begin() + y * 64 * 4)) {
            return false;
        }
    }
    for (std::size_t index = 0; index < pixels.size(); index += 4) {
        const auto gray = pixels[index];
        if (pixels[index + 1] != gray || pixels[index + 2] != gray || pixels[index + 3] != 255) {
            return false;
        }
    }
    // Captured strip anchors from the running Drip 1.8.9 atlas (+0x30 record).
    return pixels[0] == 104 && pixels[27 * 4] == 24 && pixels[43 * 4] == 255;
}

}

int main() {
    if (!check_text()) {
        std::cerr << "World text admission or style ordering mismatch\n";
        return 1;
    }
    if (!check_tag_color_codes()) {
        std::cerr << "World tag formatting mode mismatch\n";
        return 1;
    }
    if (!check_icons()) {
        std::cerr << "World equipment admission or tie ordering mismatch\n";
        return 1;
    }
    if (!check_distance_field()) {
        std::cerr << "Signed glyph distance or saturation mismatch\n";
        return 1;
    }
    if (!check_glint_phases()) {
        return 1;
    }
    if (!check_glint_texture()) {
        std::cerr << "World icon glint texture mismatch\n";
        return 1;
    }
    return 0;
}
