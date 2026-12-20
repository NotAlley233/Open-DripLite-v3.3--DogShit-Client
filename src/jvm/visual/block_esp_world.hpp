#pragma once

#include "bed_plates_world.hpp"
#include "../../modules/visual/block_esp_palette.hpp"
#include "../../modules/visual/block_esp_scan.hpp"

namespace opendrip {

// The world and class references belong to the caller's tick frame.
class BlockHighlightWorldReader {
public:
    bool bind(JNIEnv* env, GameVersion version, jclass client_type, jobject world,
              const BlockHighlightPalette& palette, std::int32_t mode, BlockDescriptionPalette& descriptions);
    std::optional<std::int32_t> minimum_y() const;
    BlockHighlightScanWorld world();

private:
    void scan_chunk(std::int32_t x, std::int32_t z, std::int32_t sections, std::int32_t world_min_y,
                    std::vector<BlockHighlightRecord>& append) const;
    void validate_range(BlockHighlightRecord* first, std::size_t count, std::int32_t world_min_y) const;
    void validate_legacy(BlockHighlightRecord* first, std::size_t count) const;
    void validate_modern(BlockHighlightRecord* first, std::size_t count, std::int32_t world_min_y) const;

    JNIEnv* env_{};
    ChunkSectionReader sections_;
    const BlockHighlightPalette* palette_{};
    BlockDescriptionPalette* descriptions_{};
    std::int32_t mode_{};
    bool modern_{};
};

}
