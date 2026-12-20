#include "name_tags_held_item.hpp"

#include <array>

namespace opendrip {
namespace {

constexpr std::uint32_t wood = 0xffa06540u;
constexpr std::uint32_t stone = 0xffa0a0a0u;
constexpr std::uint32_t iron = 0xffd8d8d8u;
constexpr std::uint32_t diamond = 0xff00eabfu;
constexpr std::uint32_t netherite = 0xff542e49u;
constexpr std::uint32_t gold = 0xfff1e52eu;

struct FixedGlyph {
    int legacy_id, modern_id;
    std::uint8_t glyph;
};

constexpr FixedGlyph fixed_glyphs[]{
    {30, 201, 0x2e},    // Cobweb
    {65, 317, 0x17},    // Ladder
    {426, 1201, 0x0e},  // End crystal (unregistered in 1.8.9)
    {359, 1032, 0x25},  // Shears
    {262, 833, 0x01},   // Arrow
    {327, 943, 0x18},   // Lava bucket
    {326, 942, 0x2d},   // Water bucket
    {335, 947, 0x1f},   // Milk bucket
    {325, 941, 0x06},   // Empty bucket
    {332, 945, 0x28},   // Snowball
    {344, 960, 0x0d},   // Egg
    {368, 1042, 0x21},  // Ender pearl
    {322, 915, 0x12},   // Golden apple
    {588, 916, 0x14},   // Enchanted golden apple (no separate registration in 1.8.9)
    {346, 980, 0x24},   // Fishing rod
    {0, 1214, 0x26},    // Shield
    {0, 1243, 0x0c},    // Crossbow
    {0, 1140, 0x2f},    // Wind charge
    {0, 1215, 0x2b},    // Totem of undying
    {259, 829, 0x11},   // Flint and steel
    {385, 1139, 0x10},  // Fire charge
};

struct SwordColor {
    int legacy_id, modern_id;
    std::uint32_t argb;
};

constexpr SwordColor sword_colors[]{
    {268, 849, wood}, {283, 859, gold}, {272, 854, stone},
    {267, 864, iron}, {276, 869, diamond}, {0, 874, netherite},
};

struct ToolColor {
    float speed;
    std::uint32_t argb;
};

constexpr ToolColor tool_colors[]{
    {2.0f, wood}, {4.0f, stone}, {6.0f, iron},
    {8.0f, diamond}, {9.0f, netherite}, {12.0f, gold},
};

constexpr std::array<std::uint32_t, 15> wool_metadata_colors{
    0xffd87f33u, 0xffb24cd8u, 0xff6699d8u, 0xffe5e533u, 0xff7fcc19u,
    0xfff27fa5u, 0xff4c4c4cu, 0xff999999u, 0xff4c7f99u, 0xff7f3fb2u,
    0xff334cb2u, 0xff664c33u, 0xff667f33u, 0xff993333u, 0xff191919u,
};

}

std::uint8_t fixed_player_tag_held_glyph(bool modern, int id) noexcept {
    if (id == 0) {
        return 0;
    }
    for (const auto& rule : fixed_glyphs) {
        if (id == (modern ? rule.modern_id : rule.legacy_id)) {
            return rule.glyph;
        }
    }
    // Pufferfish, salmon, cod, tropical fish and axolotl buckets also use the water bucket glyph.
    if (modern && id >= 948 && id <= 952) {
        return 0x2d;
    }
    return 0;
}

std::uint32_t player_tag_sword_color(bool modern, int id) noexcept {
    for (const auto& rule : sword_colors) {
        const int sword_id = modern ? rule.modern_id : rule.legacy_id;
        if (sword_id != 0 && id == sword_id) {
            return rule.argb;
        }
    }
    return modern ? netherite : diamond;
}

std::uint32_t player_tag_tool_color(float speed) noexcept {
    for (const auto& rule : tool_colors) {
        if (speed == rule.speed) {
            return rule.argb;
        }
    }
    return wood;
}

bool is_player_tag_wool(bool modern, int id) noexcept {
    return modern ? (id >= 202 && id <= 217) : id == 35;
}

std::optional<std::uint32_t> player_tag_wool_metadata_color(int metadata) noexcept {
    if (metadata < 1 || metadata > static_cast<int>(wool_metadata_colors.size())) {
        return std::nullopt;
    }
    return wool_metadata_colors[static_cast<std::size_t>(metadata - 1)];
}

}
