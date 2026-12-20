#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace opendrip::equipment_icons {

inline constexpr float tile_size = 16.f;
inline constexpr std::array<std::size_t, 6> quad_triangles{0, 3, 1, 0, 2, 3};

using IconPoint = std::array<float, 2>;
using IconQuad = std::array<IconPoint, 4>;
using IconShape = std::initializer_list<IconQuad>;

constexpr IconQuad icon_quad(IconPoint a, IconPoint b, IconPoint c, IconPoint d) {
    // Convert clockwise tile coordinates to the renderer's quad corner order.
    return {a, b, d, c};
}

constexpr IconQuad icon_rect(float left, float top, float right, float bottom) {
    return icon_quad({left, top}, {right, top}, {right, bottom}, {left, bottom});
}

constexpr IconQuad icon_triangle(IconPoint a, IconPoint b, IconPoint c) {
    return icon_quad(a, b, c, c);
}

inline IconShape shape(std::int32_t glyph) {
    // Procedural silhouettes in the type-2 font's 16-by-16 tile coordinates.
    static constexpr IconShape helmet{
        icon_rect(3, 2, 13, 4), icon_rect(2, 4, 14, 9), icon_rect(2, 9, 5, 12), icon_rect(11, 9, 14, 12),
    };
    static constexpr IconShape chest{
        icon_rect(3, 2, 13, 4), icon_rect(1, 4, 15, 8), icon_rect(4, 8, 12, 12), icon_rect(5, 12, 11, 14),
    };
    static constexpr IconShape leggings{
        icon_rect(4, 2, 12, 4), icon_rect(3, 4, 13, 7), icon_rect(3, 7, 7, 14), icon_rect(9, 7, 13, 14),
    };
    static constexpr IconShape boots{
        icon_rect(3, 4, 7, 11), icon_rect(9, 4, 13, 11), icon_rect(1, 11, 7, 14), icon_rect(9, 11, 15, 14),
    };
    static constexpr IconShape arrow{
        icon_quad({2, 12}, {11, 3}, {13, 5}, {4, 14}),
        icon_triangle({9, 2}, {14, 2}, {14, 7}),
        icon_triangle({2, 8}, {5, 11}, {2, 14}), icon_triangle({2, 14}, {5, 11}, {8, 14}),
    };
    static constexpr IconShape axe{
        icon_quad({2, 13}, {10, 5}, {12, 7}, {4, 15}),
        icon_quad({6, 5}, {10, 1}, {15, 6}, {10, 11}),
        icon_triangle({10, 11}, {15, 6}, {14, 11}),
    };
    static constexpr IconShape block{
        icon_quad({8, 1}, {14, 4}, {8, 7}, {2, 4}),
        icon_quad({2, 4}, {4, 5}, {4, 11}, {2, 12}),
        icon_quad({7, 6}, {9, 6}, {9, 14}, {7, 14}),
        icon_quad({12, 5}, {14, 4}, {14, 12}, {12, 11}),
        icon_quad({2, 12}, {4, 11}, {8, 13}, {8, 15}),
        icon_quad({8, 13}, {12, 11}, {14, 12}, {8, 15}),
    };
    static constexpr IconShape bow{
        icon_quad({3, 5}, {6, 1}, {10, 1}, {5, 6}),
        icon_rect(3, 5, 5, 11), icon_quad({3, 11}, {5, 10}, {10, 15}, {6, 15}),
        icon_rect(9, 2, 10.5f, 14),
        icon_rect(4, 7, 12, 8.5f), icon_triangle({11, 5.5f}, {15, 7.75f}, {11, 10}),
    };
    static constexpr IconShape empty_bucket{
        icon_rect(2, 4, 14, 6), icon_rect(5, 12, 11, 14),
        icon_quad({2, 5}, {4, 5}, {7, 14}, {5, 14}),
        icon_quad({12, 5}, {14, 5}, {11, 14}, {9, 14}),
    };
    static constexpr IconShape crossbow{
        icon_rect(7, 2, 9, 15), icon_rect(3, 7, 13, 8.5f),
        icon_quad({1, 7}, {5, 4}, {6, 6}, {2, 9}), icon_rect(5, 4, 11, 6),
        icon_quad({10, 6}, {11, 4}, {15, 7}, {14, 9}), icon_rect(6, 12, 10, 14),
    };
    static constexpr IconShape egg{
        icon_quad({7, 2}, {9, 2}, {11, 5}, {5, 5}),
        icon_quad({5, 5}, {11, 5}, {13, 10}, {3, 10}),
        icon_quad({3, 10}, {13, 10}, {11, 14}, {5, 14}),
    };
    static constexpr IconShape ender_crystal{
        icon_quad({8, 1}, {13, 6}, {11, 6}, {8, 3.5f}),
        icon_quad({3, 6}, {8, 1}, {8, 3.5f}, {5, 6}),
        icon_quad({3, 6}, {5, 6}, {8, 8.5f}, {8, 11}),
        icon_quad({11, 6}, {13, 6}, {8, 11}, {8, 8.5f}),
        icon_rect(7, 5, 9, 7), icon_rect(3, 12, 13, 14),
    };
    static constexpr IconShape end_stone{
        icon_quad({4, 2}, {12, 2}, {14, 5}, {2, 5}),
        icon_quad({2, 5}, {5, 5}, {4, 8}, {2, 8}),
        icon_quad({8, 5}, {14, 5}, {14, 8}, {7, 8}),
        icon_rect(2, 8, 14, 10),
        icon_quad({2, 10}, {8, 10}, {7, 12}, {2, 12}),
        icon_quad({11, 10}, {14, 10}, {14, 12}, {10, 12}),
        icon_quad({2, 12}, {14, 12}, {12, 14}, {4, 14}),
    };
    static constexpr IconShape fire_charge{
        icon_triangle({5, 8}, {10, 1}, {11, 10}),
        icon_triangle({9, 10}, {13, 5}, {14, 11}),
        icon_quad({2, 9}, {5, 5}, {8, 12}, {3, 13}),
        icon_quad({3, 10}, {14, 10}, {12, 14}, {5, 14}),
    };
    static constexpr IconShape flint_and_steel{
        icon_quad({1, 9}, {5, 5}, {7, 6}, {3, 10}),
        icon_quad({1, 9}, {3, 9}, {6, 12}, {5, 14}),
        icon_quad({5, 14}, {9, 10}, {11, 10}, {8, 14}),
        icon_triangle({5, 10}, {8, 7}, {9, 10}),
        icon_rect(11, 2, 13, 5), icon_rect(10, 3, 14, 4), icon_rect(13, 6, 15, 8),
    };
    static constexpr IconShape golden_apple{
        icon_rect(7, 2, 9, 6), icon_quad({9, 3}, {13, 1}, {12, 4}, {9, 4}),
        icon_quad({2, 7}, {5, 4}, {10, 6}, {3, 11}),
        icon_quad({7, 6}, {11, 4}, {14, 7}, {13, 11}),
        icon_quad({2, 9}, {14, 9}, {11, 14}, {5, 14}), icon_rect(6, 6, 10, 10),
    };
    static constexpr IconShape glass{
        icon_rect(2, 2, 14, 3.5f), icon_rect(2, 12.5f, 14, 14),
        icon_rect(2, 3.5f, 3.5f, 12.5f), icon_rect(12.5f, 3.5f, 14, 12.5f),
        icon_quad({4.5f, 8}, {8, 4.5f}, {9.5f, 4.5f}, {4.5f, 9.5f}),
        icon_quad({7, 11.5f}, {11.5f, 7}, {11.5f, 8.5f}, {8.5f, 11.5f}),
    };
    static constexpr IconShape enchanted_apple{
        icon_rect(5, 3, 7, 7), icon_quad({1, 8}, {3, 5}, {8, 7}, {2, 12}),
        icon_quad({5, 7}, {9, 5}, {12, 8}, {11, 12}),
        icon_quad({1, 9}, {12, 9}, {10, 14}, {3, 14}),
        icon_quad({12, 1}, {13, 4}, {12, 7}, {11, 4}),
        icon_quad({9, 4}, {12, 3}, {15, 4}, {12, 5}),
    };
    static constexpr IconShape hoe{
        icon_quad({3, 13}, {11, 4}, {13, 6}, {5, 15}),
        icon_quad({3, 4}, {9, 2}, {13, 4}, {5, 6}), icon_triangle({3, 4}, {5, 6}, {2, 8}),
    };
    static constexpr IconShape ladder{
        icon_rect(3, 1, 5, 15), icon_rect(11, 1, 13, 15),
        icon_rect(5, 3, 11, 5), icon_rect(5, 7, 11, 9), icon_rect(5, 11, 11, 13),
    };
    static constexpr IconShape lava_bucket{
        icon_quad({2, 7}, {14, 7}, {11, 14}, {5, 14}),
        icon_triangle({4, 7}, {7, 3}, {9, 7}), icon_triangle({8, 7}, {11, 2}, {12, 7}),
    };
    static constexpr IconShape mace{
        icon_quad({2, 13}, {9, 6}, {11, 8}, {4, 15}),
        icon_quad({5, 5}, {8, 2}, {13, 2}, {15, 5}),
        icon_quad({5, 5}, {15, 5}, {12, 9}, {8, 9}), icon_rect(9, 1, 12, 2),
    };
    static constexpr IconShape milk_bucket{
        icon_quad({2, 6}, {4, 6}, {7, 14}, {5, 14}),
        icon_quad({12, 6}, {14, 6}, {11, 14}, {9, 14}), icon_rect(5, 12, 11, 14),
        icon_triangle({5, 8}, {8, 2}, {11, 8}), icon_quad({5, 8}, {11, 8}, {9, 10}, {7, 10}),
    };
    static constexpr IconShape obsidian{
        icon_quad({2, 5}, {7, 1}, {11, 2}, {14, 5}),
        icon_quad({2, 5}, {9, 5}, {6, 8}, {1, 8}),
        icon_quad({11, 5}, {14, 5}, {15, 8}, {8.5f, 8}),
        icon_quad({1, 8}, {6, 8}, {9, 11}, {2, 11}),
        icon_quad({8.5f, 8}, {15, 8}, {14, 11}, {11, 11}),
        icon_quad({2, 11}, {14, 11}, {11, 15}, {7, 15}),
    };
    static constexpr IconShape ender_pearl{
        icon_quad({5, 2}, {11, 2}, {10.5f, 4.5f}, {5.5f, 4.5f}),
        icon_quad({2, 5}, {5, 2}, {5.5f, 4.5f}, {4.5f, 6.5f}),
        icon_quad({2, 5}, {4.5f, 6.5f}, {4.5f, 9.5f}, {2, 11}),
        icon_quad({2, 11}, {4.5f, 9.5f}, {5.5f, 11.5f}, {5, 14}),
        icon_quad({5, 14}, {5.5f, 11.5f}, {10.5f, 11.5f}, {11, 14}),
        icon_quad({10.5f, 4.5f}, {11, 2}, {14, 5}, {11.5f, 6.5f}),
        icon_quad({11.5f, 6.5f}, {14, 5}, {14, 11}, {11.5f, 9.5f}),
        icon_quad({11.5f, 9.5f}, {14, 11}, {11, 14}, {10.5f, 11.5f}),
        icon_quad({8, 6}, {10, 8}, {8, 10}, {6, 8}),
    };
    static constexpr IconShape pickaxe{
        icon_quad({2, 13}, {10, 4}, {12, 6}, {4, 15}),
        icon_quad({3, 3}, {8, 1}, {12, 3}, {5, 5}),
        icon_quad({11, 3}, {13, 4}, {14, 9}, {11, 7}),
        icon_triangle({11, 7}, {14, 9}, {13, 12}),
    };
    static constexpr IconShape potion{
        icon_rect(5, 2, 11, 4), icon_rect(6, 4, 10, 7),
        icon_quad({6, 6}, {10, 6}, {14, 10}, {2, 10}),
        icon_quad({2, 10}, {14, 10}, {12, 14}, {4, 14}),
    };
    static constexpr IconShape fishing_rod{
        icon_quad({1, 13}, {9, 2}, {11, 4}, {3, 15}),
        icon_rect(9, 2, 14, 3.5f), icon_rect(12.5f, 3.5f, 14, 12),
        icon_quad({9, 10}, {10.5f, 10}, {12, 13}, {10, 14}),
        icon_quad({10, 14}, {12.5f, 12}, {14, 12}, {13, 14}),
    };
    static constexpr IconShape shears{
        icon_triangle({3, 1}, {11, 9}, {7, 9}), icon_triangle({5, 9}, {13, 1}, {9, 9}),
        icon_rect(2, 9, 7, 10.5f), icon_rect(2, 13.5f, 7, 15),
        icon_rect(2, 10.5f, 3.5f, 13.5f), icon_rect(5.5f, 10.5f, 7, 13.5f),
        icon_rect(9, 9, 14, 10.5f), icon_rect(9, 13.5f, 14, 15),
        icon_rect(9, 10.5f, 10.5f, 13.5f), icon_rect(12.5f, 10.5f, 14, 13.5f),
    };
    static constexpr IconShape shield{
        icon_quad({8, 1}, {14, 3}, {14, 7}, {8, 7}),
        icon_quad({2, 3}, {8, 1}, {8, 7}, {2, 7}),
        icon_quad({2, 7}, {14, 7}, {12, 11}, {4, 11}), icon_triangle({4, 11}, {12, 11}, {8, 15}),
    };
    static constexpr IconShape shovel{
        icon_rect(7, 7, 9, 15), icon_rect(6, 12, 10, 14),
        icon_quad({5, 1}, {11, 1}, {12, 6}, {4, 6}), icon_quad({4, 6}, {12, 6}, {9, 9}, {7, 9}),
    };
    static constexpr IconShape snowball{
        icon_quad({5, 3}, {11, 3}, {14, 6}, {2, 6}),
        icon_rect(2, 6, 14, 10), icon_quad({2, 10}, {14, 10}, {11, 13}, {5, 13}),
    };
    static constexpr IconShape splash_potion{
        icon_quad({9, 4}, {12, 1}, {15, 4}, {12, 7}),
        icon_quad({9, 4}, {12, 7}, {9, 10}, {6, 7}),
        icon_quad({6, 6}, {12, 9}, {8, 14}, {3, 11}),
        icon_quad({3, 11}, {8, 14}, {5, 15}, {2, 13}),
        icon_rect(2, 4, 4, 6), icon_rect(5, 1, 7, 3),
    };
    static constexpr IconShape sword{
        icon_quad({3, 11}, {10, 3}, {13, 5}, {5, 13}),
        icon_triangle({10, 3}, {14, 2}, {13, 5}),
        icon_quad({3, 8}, {4.5f, 7}, {9, 11.5f}, {7.5f, 13}),
        icon_quad({1, 13}, {3, 11}, {5, 13}, {3, 15}),
    };
    static constexpr IconShape totem{
        icon_rect(6, 1, 10, 4), icon_rect(5, 5, 11, 11),
        icon_quad({1, 5}, {5, 6}, {6, 10}, {2, 8}),
        icon_quad({10, 10}, {11, 6}, {15, 5}, {14, 8}),
        icon_quad({5, 11}, {11, 11}, {9, 14}, {7, 14}),
    };
    static constexpr IconShape trident{
        icon_rect(7, 3, 9, 15), icon_rect(3, 4, 4.5f, 8), icon_rect(11.5f, 4, 13, 8),
        icon_rect(3, 7, 13, 9), icon_triangle({6, 4}, {8, 1}, {10, 4}),
        icon_triangle({2, 5}, {3.75f, 2}, {5.5f, 5}), icon_triangle({10.5f, 5}, {12.25f, 2}, {14, 5}),
    };
    static constexpr IconShape water_bucket{
        icon_quad({2, 5}, {5, 7}, {5, 9}, {3, 9}),
        icon_quad({5, 7}, {9, 5}, {9, 9}, {5, 9}), icon_quad({9, 5}, {12, 7}, {12, 9}, {9, 9}),
        icon_quad({12, 7}, {14, 6}, {13, 9}, {12, 9}),
        icon_quad({3, 9}, {13, 9}, {11, 14}, {5, 14}),
    };
    static constexpr IconShape cobweb{
        icon_rect(7.25f, 1, 8.75f, 15), icon_rect(1, 7.25f, 15, 8.75f),
        icon_quad({2, 3}, {3, 2}, {14, 13}, {13, 14}),
        icon_quad({2, 13}, {13, 2}, {14, 3}, {3, 14}),
        icon_quad({3, 8}, {8, 3}, {8, 4.75f}, {4.75f, 8}),
        icon_quad({8, 3}, {13, 8}, {11.25f, 8}, {8, 4.75f}),
        icon_quad({3, 8}, {4.75f, 8}, {8, 11.25f}, {8, 13}),
        icon_quad({11.25f, 8}, {13, 8}, {8, 13}, {8, 11.25f}),
    };
    static constexpr IconShape wind_charge{
        icon_quad({5, 4}, {8, 2}, {13, 3}, {11, 5}),
        icon_quad({11, 5}, {13, 3}, {15, 7}, {12, 9}),
        icon_quad({9, 9}, {12, 7.5f}, {15, 7}, {13, 11}),
        icon_rect(1, 6, 8, 7.5f), icon_rect(3, 10, 9, 11.5f), icon_rect(1, 13, 6, 14.5f),
    };
    static constexpr IconShape wool{
        icon_quad({2, 6}, {4, 3}, {7, 2}, {7, 6}),
        icon_quad({7, 3}, {11, 2}, {14, 5}, {13, 7}),
        icon_quad({2, 6}, {13, 6}, {14, 11}, {2, 11}),
        icon_quad({2, 11}, {8, 10}, {8, 13}, {4, 14}),
        icon_quad({8, 10}, {14, 11}, {12, 14}, {8, 13}),
    };
    static constexpr IconShape unknown_item{
        icon_rect(4, 3, 12, 5), icon_rect(3, 5, 13, 9), icon_rect(4, 9, 12, 11), icon_rect(6, 11, 10, 13),
    };

    switch (glyph) {
    case 0x01: return arrow;
    case 0x02: return axe;
    case 0x03: return block;
    case 0x04: case 0x07: case 0x19: return boots;
    case 0x05: return bow;
    case 0x06: return empty_bucket;
    case 0x08: case 0x0b: case 0x1c: return chest;
    case 0x09: case 0x15: case 0x1a: return helmet;
    case 0x0a: case 0x1b: case 0x1d: return leggings;
    case 0x0c: return crossbow;
    case 0x0d: return egg;
    case 0x0e: return ender_crystal;
    case 0x0f: return end_stone;
    case 0x10: return fire_charge;
    case 0x11: return flint_and_steel;
    case 0x12: return golden_apple;
    case 0x13: return glass;
    case 0x14: return enchanted_apple;
    case 0x16: return hoe;
    case 0x17: return ladder;
    case 0x18: return lava_bucket;
    case 0x1e: return mace;
    case 0x1f: return milk_bucket;
    case 0x20: return obsidian;
    case 0x21: return ender_pearl;
    case 0x22: return pickaxe;
    case 0x23: return potion;
    case 0x24: return fishing_rod;
    case 0x25: return shears;
    case 0x26: return shield;
    case 0x27: return shovel;
    case 0x28: return snowball;
    case 0x29: return splash_potion;
    case 0x2a: return sword;
    case 0x2b: return totem;
    case 0x2c: return trident;
    case 0x2d: return water_bucket;
    case 0x2e: return cobweb;
    case 0x2f: return wind_charge;
    case 0x30: return wool;
    default: return unknown_item;
    }
}

}
