#include "block_esp_mesh.hpp"

#include <algorithm>
#include <unordered_map>

namespace opendrip {

const std::array<BlockHighlightVertex, 24> block_highlight_vertices{{
    {{-0.5f, -0.5f, -0.5f}, 2.0f}, {{0.5f, -0.5f, -0.5f}, 2.0f},
    {{0.5f, -0.5f, 0.5f}, 2.0f}, {{-0.5f, -0.5f, 0.5f}, 2.0f},
    {{-0.5f, 0.5f, -0.5f}, 1.0f}, {{0.5f, 0.5f, -0.5f}, 1.0f},
    {{0.5f, 0.5f, 0.5f}, 1.0f}, {{-0.5f, 0.5f, 0.5f}, 1.0f},
    {{-0.5f, 0.5f, -0.5f}, 4.0f}, {{-0.5f, -0.5f, -0.5f}, 4.0f},
    {{-0.5f, -0.5f, 0.5f}, 4.0f}, {{-0.5f, 0.5f, 0.5f}, 4.0f},
    {{0.5f, 0.5f, -0.5f}, 8.0f}, {{0.5f, -0.5f, -0.5f}, 8.0f},
    {{0.5f, -0.5f, 0.5f}, 8.0f}, {{0.5f, 0.5f, 0.5f}, 8.0f},
    {{-0.5f, 0.5f, 0.5f}, 16.0f}, {{-0.5f, -0.5f, 0.5f}, 16.0f},
    {{0.5f, -0.5f, 0.5f}, 16.0f}, {{0.5f, 0.5f, 0.5f}, 16.0f},
    {{-0.5f, 0.5f, -0.5f}, 32.0f}, {{-0.5f, -0.5f, -0.5f}, 32.0f},
    {{0.5f, -0.5f, -0.5f}, 32.0f}, {{0.5f, 0.5f, -0.5f}, 32.0f},
}};

const std::array<std::uint16_t, 36> block_highlight_indices{{
    0, 1, 2, 0, 2, 3,
    4, 7, 6, 4, 6, 5,
    8, 9, 10, 8, 10, 11,
    12, 15, 14, 12, 14, 13,
    16, 17, 18, 16, 18, 19,
    23, 22, 21, 23, 21, 20,
}};

namespace {

constexpr std::size_t instance_limit = 500'000;

std::uint64_t position_key(const std::array<std::int32_t, 3>& position, int offset_x = 0, int offset_z = 0) {
    const auto x = static_cast<std::uint16_t>(static_cast<std::uint32_t>(position[0]) + offset_x);
    const auto y = static_cast<std::uint16_t>(position[1]);
    const auto z = static_cast<std::uint16_t>(static_cast<std::uint32_t>(position[2]) + offset_z);
    return (std::uint64_t{z} << 32) | (std::uint64_t{y} << 16) | x;
}

using PositionIndex = std::unordered_map<std::uint64_t, const BlockHighlightRecord*>;

void connect_chest(const PositionIndex& positions, const BlockHighlightRecord& record,
                   BlockHighlightInstance& instance) {
    constexpr int directions[][2] = {{0, 1}, {0, -1}, {1, 0}, {-1, 0}};
    for (const auto& direction : directions) {
        const auto neighbor = positions.find(position_key(record.position, direction[0], direction[1]));
        if (neighbor == positions.end() || neighbor->second->normal_chest != record.normal_chest ||
            neighbor->second->trapped_chest != record.trapped_chest) {
            continue;
        }
        const auto axis = direction[0] == 0 ? 2 : 0;
        instance.center[axis] += direction[0] + direction[1] > 0 ? 0.0625f : -0.0625f;
        instance.extent[axis] += 0.125f;
        return;
    }
}

}

BlockHighlightMesh build_block_highlight_mesh(const std::vector<BlockHighlightRecord>& records,
                                              const std::array<BlockHighlightMaterial, 256>& materials,
                                              const BlockHighlightMeshSettings& settings) {
    PositionIndex positions;
    positions.reserve(records.size());
    for (const auto& record : records) {
        positions[position_key(record.position)] = &record;
    }

    BlockHighlightMesh mesh;
    mesh.ordinary.reserve(std::min(records.size(), instance_limit));
    const float color_divisor = settings.effects_mode ? 2.0f : 1.5f;
    const bool require_validation = settings.validation_mode &&
        (settings.validate || (settings.mode == 1 && settings.version_selection < 36));
    for (const auto& record : records) {
        if (mesh.ordinary.size() == instance_limit || mesh.separate.size() == instance_limit) {
            break;
        }
        if (record.class_id < 0 || static_cast<std::size_t>(record.class_id) >= materials.size()) {
            continue;
        }
        const auto& rgba = materials[record.class_id].rgba;
        if ((rgba[0] == 0.0f && rgba[1] == 0.0f && rgba[2] == 0.0f) ||
            (require_validation && !record.validated)) {
            continue;
        }

        const float height = record.first_override == 0.0f ? 1.0f : record.first_override;
        const float extent = record.second_override == 0.0f ? 1.0f : record.second_override;
        BlockHighlightInstance instance{
            {static_cast<float>(record.position[0]) + 0.5f, static_cast<float>(record.position[1]) + 0.5f,
             static_cast<float>(record.position[2]) + 0.5f},
            {rgba[0] / color_divisor, rgba[1] / color_divisor, rgba[2] / color_divisor, 1.0f},
            {extent, extent * height, extent},
            0.0f,
        };
        if (extent != 1.0f) {
            instance.center[1] += (extent - 1.0f) * 0.5f;
        }
        if (height != 1.0f) {
            instance.center[1] += (height - 1.0f) * 0.5f;
        }
        if (record.normal_chest || record.trapped_chest) {
            connect_chest(positions, record, instance);
        }
        (record.separate_layer ? mesh.separate : mesh.ordinary).push_back(instance);
    }
    return mesh;
}

}
