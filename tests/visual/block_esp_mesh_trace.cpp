#include "modules/visual/block_esp_mesh.hpp"

#include <cstring>
#include <iostream>

namespace {

float read_float() {
    std::uint32_t bits = 0;
    std::cin >> bits;
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void write_float(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    std::cout << ' ' << bits;
}

void write_instances(const std::vector<opendrip::BlockHighlightInstance>& instances) {
    std::cout << instances.size();
    for (const auto& instance : instances) {
        for (float value : instance.center) {
            write_float(value);
        }
        for (float value : instance.rgba) {
            write_float(value);
        }
        for (float value : instance.extent) {
            write_float(value);
        }
        write_float(instance.face_exclusions);
    }
    std::cout << '\n';
}

}

int main() {
    using namespace opendrip;
    for (const auto& vertex : block_highlight_vertices) {
        for (float value : vertex.position) {
            write_float(value);
        }
        write_float(vertex.face);
    }
    std::cout << '\n';
    for (const auto index : block_highlight_indices) {
        std::cout << ' ' << index;
    }
    std::cout << '\n';

    BlockHighlightMeshSettings settings;
    std::size_t record_count, material_count;
    while (std::cin >> settings.version_selection >> settings.mode >> settings.validate >> settings.validation_mode >>
           settings.effects_mode >> record_count >> material_count) {
        std::array<BlockHighlightMaterial, 256> materials{};
        for (std::size_t i = 0; i < material_count; ++i) {
            std::size_t class_id;
            std::cin >> class_id;
            for (auto& value : materials.at(class_id).rgba) {
                value = read_float();
            }
        }
        std::vector<BlockHighlightRecord> records(record_count);
        for (auto& record : records) {
            auto& p = record.position;
            std::cin >> p[0] >> p[1] >> p[2] >> record.class_id;
            record.first_override = read_float();
            record.second_override = read_float();
            std::cin >> record.separate_layer >> record.normal_chest >> record.trapped_chest >> record.validated;
        }
        if (!std::cin) {
            return 1;
        }
        const auto mesh = build_block_highlight_mesh(records, materials, settings);
        write_instances(mesh.ordinary);
        write_instances(mesh.separate);
    }
}
