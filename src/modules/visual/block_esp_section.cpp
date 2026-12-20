#include "block_esp_section.hpp"

#include <algorithm>

namespace opendrip {
namespace {

constexpr std::uint32_t section_size = 4096;

bool visible(const BlockHighlightMaterial& material, bool unordered_visible) {
    return std::any_of(material.rgba.begin(), material.rgba.begin() + 3, [unordered_visible](float component) {
        return unordered_visible ? !(component <= 0.0f) : component > 0.0f;
    });
}

std::array<std::int32_t, 3> block_position(std::array<std::int32_t, 3> origin, std::uint32_t index) {
    const std::array offsets{index & 15u, (index >> 8) & 15u, (index >> 4) & 15u};
    for (std::size_t i = 0; i < origin.size(); ++i) {
        origin[i] = static_cast<std::int32_t>(static_cast<std::uint32_t>(origin[i]) + offsets[i]);
    }
    return origin;
}

void append_air(std::array<std::int32_t, 3> origin, std::uint32_t index,
                std::vector<BlockHighlightRecord>& append) {
    append.push_back({block_position(origin, index), 0, 1.0f, 1.0f});
}

void append_solid(std::array<std::int32_t, 3> origin, std::uint32_t index, std::size_t class_id,
                  const BlockHighlightMaterial& material, std::vector<BlockHighlightRecord>& append) {
    append.push_back({block_position(origin, index), static_cast<std::int32_t>(class_id),
                      material.height_override, material.extent_override, material.separate_layer,
                      class_id == 54, class_id == 146});
}

template <typename State>
void append_legacy(const std::array<State, section_size>& states,
                   std::array<std::int32_t, 3> origin, std::int32_t mode,
                   const std::array<BlockHighlightMaterial, 256>& materials,
                   std::vector<BlockHighlightRecord>& append) {
    // The precheck reads 4,096 bytes with either state width.
    constexpr auto precheck = section_size / sizeof(State);
    if (std::all_of(states.begin(), states.begin() + precheck, [](State raw) { return raw == 0; })) {
        return;
    }

    const bool air_only = mode == 1 && visible(materials[0], true);
    for (std::uint32_t index = 0; index < section_size; ++index) {
        const auto state = static_cast<std::uint32_t>(states[index]) << (sizeof(State) == 1 ? 4 : 0);
        if (state == 0) {
            if (air_only) {
                append_air(origin, index, append);
            }
            continue;
        }
        if (air_only || state == 0x10 || state == 0x20 || state == 0x30 || state == 0x70) {
            continue;
        }
        const auto class_id = state >> 4;
        if (class_id < materials.size() && visible(materials[class_id], false)) {
            append_solid(origin, index, class_id, materials[class_id], append);
        }
    }
}

std::uint64_t arithmetic_shift(std::uint64_t word, std::uint32_t shift) {
    const auto shifted = word >> shift;
    if (shift != 0 && (word >> 63) != 0) {
        return shifted | (~std::uint64_t{0} << (64 - shift));
    }
    return shifted;
}

} // namespace

void append_block_highlight_legacy_section(const std::array<std::uint16_t, 4096>& states,
                                           std::array<std::int32_t, 3> origin, std::int32_t mode,
                                           const std::array<BlockHighlightMaterial, 256>& materials,
                                           std::vector<BlockHighlightRecord>& append) {
    append_legacy(states, origin, mode, materials, append);
}

void append_block_highlight_legacy_section(const std::array<std::uint8_t, 4096>& states,
                                           std::array<std::int32_t, 3> origin, std::int32_t mode,
                                           const std::array<BlockHighlightMaterial, 256>& materials,
                                           std::vector<BlockHighlightRecord>& append) {
    append_legacy(states, origin, mode, materials, append);
}

void append_block_highlight_modern_section(const std::vector<std::uint64_t>& words, std::int32_t bits,
                                           const std::array<std::int32_t, 256>& classes,
                                           std::array<std::int32_t, 3> origin, std::int32_t mode,
                                           bool contiguous,
                                           const std::array<BlockHighlightMaterial, 256>& materials,
                                           std::vector<BlockHighlightRecord>& append) {
    if (bits <= 0 || bits > 32 ||
        std::none_of(classes.begin(), classes.end(), [](std::int32_t id) { return id > 0; })) {
        return;
    }
    const auto width = static_cast<std::uint32_t>(bits);
    const auto mask = ~(0xffffffffu << (width & 31u));
    const auto append_class = [&](std::uint32_t index, std::int32_t id) {
        const auto class_id = static_cast<std::size_t>(id);
        if (id > 0 && class_id < materials.size() && visible(materials[class_id], contiguous)) {
            append_solid(origin, index, class_id, materials[class_id], append);
        }
    };

    if (contiguous) {
        if (words.size() < (section_size * width + 63) / 64) {
            return;
        }
        const bool air_only = mode == 1 && visible(materials[0], true);
        for (std::uint32_t index = 0; index < section_size; ++index) {
            // This path visits Y before Z, while the data index stores Y in the high bits.
            const auto packed_index = (index & 15u) | ((index & 0xf0u) << 4) | ((index & 0xf00u) >> 4);
            const auto bit = packed_index * width;
            const auto word_index = bit / 64;
            const auto shift = bit % 64;
            auto value = arithmetic_shift(words[word_index], shift);
            if (shift + width > 64) {
                value |= words[word_index + 1] << (64 - shift);
            }
            const auto palette_index = value & mask;
            if (palette_index >= classes.size()) {
                continue;
            }
            const auto id = classes[palette_index];
            if (air_only && id == 0) {
                append_air(origin, packed_index, append);
            } else if (!air_only) {
                append_class(packed_index, id);
            }
        }
        return;
    }

    const auto entries_per_word = 64u / width;
    std::uint32_t index = 0;
    for (auto word : words) {
        for (std::uint32_t entry = 0; entry < entries_per_word; ++entry) {
            const auto palette_index = word & mask;
            word >>= width;
            if (palette_index >= classes.size()) {
                continue;
            }
            append_class(index, classes[palette_index]);
            ++index;
        }
    }
}

}
