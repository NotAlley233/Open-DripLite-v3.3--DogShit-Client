#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace opendrip {

enum class BlockHighlightCategory : std::size_t {
    emerald_ore, diamond_ore, gold_ore, iron_ore, lapis_ore, redstone_ore, quartz_ore,
    spawner, chest, ender_chest, bed, obsidian, ancient_debris, count,
};

struct BlockHighlightColor {
    bool enabled{};
    std::array<float, 3> rgb{};
};

struct BlockHighlightPaletteConfig {
    std::int32_t mode{}, span{};
    float outline_width{};
    std::uint8_t validation{};
    std::array<BlockHighlightColor, static_cast<std::size_t>(BlockHighlightCategory::count)> colors{};
};

struct BlockHighlightMaterial {
    std::array<float, 4> rgba{0, 0, 0, 1};
    float height_override{};
    float extent_override{};
    bool separate_layer{};
};

struct BlockHighlightPaletteUpdate {
    bool rebuilt{};
    bool restart_scan{};
    bool invalidate_count{};
};

class BlockHighlightPalette {
public:
    BlockHighlightPalette();

    // Called by phase 2 after checking the frame's player, world and settings.
    BlockHighlightPaletteUpdate tick(const BlockHighlightPaletteConfig& config);
    const auto& materials() const noexcept { return materials_; }

private:
    void rebuild(const BlockHighlightPaletteConfig& config);

    std::array<BlockHighlightMaterial, 256> materials_{};
    std::uint32_t scan_key_ = 0;
    std::int32_t previous_mode_ = -1;
    std::uint8_t previous_validation_ = 0;
    int refresh_counter_ = 20;
};

}
