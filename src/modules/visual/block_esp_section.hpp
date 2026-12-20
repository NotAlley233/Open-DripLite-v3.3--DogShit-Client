#pragma once

#include "block_esp_palette.hpp"
#include "block_esp_scan.hpp"

namespace opendrip {

void append_block_highlight_legacy_section(const std::array<std::uint16_t, 4096>& states,
                                           std::array<std::int32_t, 3> origin, std::int32_t mode,
                                           const std::array<BlockHighlightMaterial, 256>& materials,
                                           std::vector<BlockHighlightRecord>& append);
void append_block_highlight_legacy_section(const std::array<std::uint8_t, 4096>& states,
                                           std::array<std::int32_t, 3> origin, std::int32_t mode,
                                           const std::array<BlockHighlightMaterial, 256>& materials,
                                           std::vector<BlockHighlightRecord>& append);

// The modern palette is rebuilt per section. Unclassified entries have class 0.
void append_block_highlight_modern_section(const std::vector<std::uint64_t>& words, std::int32_t bits,
                                           const std::array<std::int32_t, 256>& classes,
                                           std::array<std::int32_t, 3> origin, std::int32_t mode,
                                           bool contiguous,
                                           const std::array<BlockHighlightMaterial, 256>& materials,
                                           std::vector<BlockHighlightRecord>& append);

}
