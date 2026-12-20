#include "modules/visual/block_esp_section.hpp"

#include <cstring>
#include <iostream>

namespace {

using namespace opendrip;

std::uint32_t bits(float value) {
    std::uint32_t number;
    std::memcpy(&number, &value, sizeof(number));
    return number;
}

bool read_float(float& value) {
    std::uint32_t number;
    if (!(std::cin >> number)) {
        return false;
    }
    std::memcpy(&value, &number, sizeof(number));
    return true;
}

template <typename State>
void trace_legacy(std::array<std::int32_t, 3> origin, std::int32_t mode,
                  const std::array<BlockHighlightMaterial, 256>& materials,
                  std::vector<BlockHighlightRecord>& records) {
    std::array<State, 4096> states{};
    for (auto& state : states) {
        unsigned value = 0;
        std::cin >> value;
        state = static_cast<State>(value);
    }
    append_block_highlight_legacy_section(states, origin, mode, materials, records);
}

}

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    char layout = 0;
    while (std::cin >> layout) {
        std::array<std::int32_t, 3> origin{};
        std::int32_t mode = 0;
        std::cin >> origin[0] >> origin[1] >> origin[2] >> mode;
        std::array<opendrip::BlockHighlightMaterial, 256> materials{};
        for (auto& material : materials) {
            if (!read_float(material.rgba[0]) || !read_float(material.rgba[1]) || !read_float(material.rgba[2]) ||
                !read_float(material.height_override) || !read_float(material.extent_override) ||
                !(std::cin >> material.separate_layer)) {
                return 1;
            }
        }
        std::vector<opendrip::BlockHighlightRecord> records;
        switch (layout) {
        case 'B':
            trace_legacy<std::uint8_t>(origin, mode, materials, records);
            break;
        case 'L':
            trace_legacy<std::uint16_t>(origin, mode, materials, records);
            break;
        case 'C':
        case 'P': {
            std::int32_t width = 0;
            std::size_t size = 0;
            std::cin >> width >> size;
            std::array<std::int32_t, 256> classes{};
            for (auto& id : classes) {
                std::cin >> id;
            }
            std::vector<std::uint64_t> words(size);
            for (auto& word : words) {
                std::cin >> word;
            }
            opendrip::append_block_highlight_modern_section(words, width, classes, origin, mode, layout == 'C',
                                                            materials, records);
            break;
        }
        default:
            return 1;
        }
        if (!std::cin) {
            return 1;
        }
        std::cout << records.size();
        for (const auto& record : records) {
            std::cout << ' ' << record.position[0] << ' ' << record.position[1] << ' ' << record.position[2] << ' '
                      << record.class_id << ' ' << bits(record.first_override) << ' ' << bits(record.second_override)
                      << ' ' << record.separate_layer << ' ' << record.normal_chest << ' ' << record.trapped_chest
                      << ' ' << record.validated;
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
