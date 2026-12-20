#include "block_esp_palette.hpp"

#include <cstring>

namespace opendrip {
namespace {

using Category = BlockHighlightCategory;

struct BlockColorRule {
    std::uint8_t classification;
    Category category;
};

constexpr BlockColorRule rules[]{
    {14, Category::gold_ore}, {15, Category::iron_ore}, {21, Category::lapis_ore}, {26, Category::bed},
    {49, Category::obsidian}, {52, Category::spawner}, {54, Category::chest}, {56, Category::diamond_ore},
    {73, Category::redstone_ore}, {74, Category::redstone_ore}, {129, Category::emerald_ore},
    {130, Category::ender_chest}, {146, Category::chest}, {153, Category::quartz_ore},
    {254, Category::chest}, {255, Category::ancient_debris},
};

std::uint32_t component_bits(float value) {
    if (value == 0.0f) {
        return 0;
    }
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

std::uint32_t scan_key(const BlockHighlightPaletteConfig& config) {
    auto key = component_bits(static_cast<float>(config.mode)) ^ component_bits(static_cast<float>(config.span)) ^
               component_bits(config.outline_width) ^ component_bits(config.validation ? 1.0f : 0.0f);
    for (const auto& color : config.colors) {
        key ^= component_bits(color.rgb[1]);
    }
    return key;
}

}

BlockHighlightPalette::BlockHighlightPalette() {
    materials_[0].height_override = 1.0f;
    materials_[0].extent_override = 1.0f;
}

BlockHighlightPaletteUpdate BlockHighlightPalette::tick(const BlockHighlightPaletteConfig& config) {
    const auto key = scan_key(config);
    const bool restart = key != scan_key_;
    const bool periodic_refresh = refresh_counter_++ >= 20;
    const bool rebuilt = periodic_refresh || restart;
    if (rebuilt) {
        rebuild(config);
    }
    if (periodic_refresh) {
        refresh_counter_ = 0;
    }
    scan_key_ = key;

    const bool invalidate = config.mode != previous_mode_ || config.validation != previous_validation_;
    previous_mode_ = config.mode;
    previous_validation_ = config.validation;
    return {rebuilt, restart, invalidate};
}

void BlockHighlightPalette::rebuild(const BlockHighlightPaletteConfig& config) {
    materials_[0].rgba = {0.5f, 0.5f, 0.5f, 1.0f};
    for (const auto& rule : rules) {
        const auto& color = config.colors[static_cast<std::size_t>(rule.category)];
        const auto rgb = color.enabled ? color.rgb : std::array<float, 3>{};
        materials_[rule.classification].rgba = {rgb[0], rgb[1], rgb[2], 1.0f};
    }

    if (!materials_[129].separate_layer) {
        constexpr std::uint8_t separate_layer[]{14, 26, 52, 54, 56, 129, 130, 146, 255};
        for (const auto classification : separate_layer) {
            materials_[classification].separate_layer = true;
        }
        materials_[26].height_override = 0.5625f;
        for (const auto classification : {54, 130, 146}) {
            materials_[classification].extent_override = 0.875f;
        }
    }
}

}
