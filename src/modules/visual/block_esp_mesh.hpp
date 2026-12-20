#pragma once

#include "block_esp_palette.hpp"
#include "block_esp_scan.hpp"

namespace opendrip {

struct BlockHighlightVertex {
    std::array<float, 3> position;
    float face;
};

struct BlockHighlightInstance {
    std::array<float, 3> center;
    std::array<float, 4> rgba;
    std::array<float, 3> extent;
    float face_exclusions;
};

struct BlockHighlightMesh {
    std::vector<BlockHighlightInstance> ordinary;
    std::vector<BlockHighlightInstance> separate;
};

struct BlockHighlightMeshSettings {
    std::int32_t version_selection{};
    std::int32_t mode{};
    bool validate{};
    bool validation_mode{};
    bool effects_mode{};
};

static_assert(sizeof(BlockHighlightVertex) == 16 && offsetof(BlockHighlightVertex, face) == 12);
static_assert(sizeof(BlockHighlightInstance) == 44 && offsetof(BlockHighlightInstance, rgba) == 12 &&
              offsetof(BlockHighlightInstance, extent) == 28 && offsetof(BlockHighlightInstance, face_exclusions) == 40);

extern const std::array<BlockHighlightVertex, 24> block_highlight_vertices;
extern const std::array<std::uint16_t, 36> block_highlight_indices;

BlockHighlightMesh build_block_highlight_mesh(const std::vector<BlockHighlightRecord>& records,
                                              const std::array<BlockHighlightMaterial, 256>& materials,
                                              const BlockHighlightMeshSettings& settings);

}
