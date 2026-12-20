#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace opendrip {

struct BlockHighlightRecord {
    std::array<std::int32_t, 3> position{};
    std::int32_t class_id{};
    float first_override{}, second_override{};
    bool separate_layer{}, normal_chest{}, trapped_chest{}, validated{};
};

struct BlockHighlightScanSettings {
    std::int32_t version_selection{};
    std::int32_t chunk_span{};
    std::int32_t mode{};
    bool validate{};
};

struct BlockHighlightScanWorld {
    void* context{};
    void (*scan_chunk)(void*, std::int32_t chunk_x, std::int32_t chunk_z, std::int32_t sections,
                       std::int32_t world_min_y, std::vector<BlockHighlightRecord>& append){};
    void (*validate_range)(void*, BlockHighlightRecord* first, std::size_t count, std::int32_t world_min_y){};
};

class BlockHighlightScan {
public:
    void tick(const std::array<double, 3>& player, std::int32_t world_min_y,
              const BlockHighlightScanSettings& settings, const BlockHighlightScanWorld& world);
    void configuration_changed(bool restart_scan, bool invalidate_count) noexcept;
    void clear() noexcept;

    const std::vector<BlockHighlightRecord>& records() const noexcept { return published_; }
    bool validation_mode() const noexcept { return validation_mode_; }
    bool take_dirty() noexcept;

private:
    void validate(std::int32_t version_selection, std::int32_t world_min_y, const BlockHighlightScanWorld& world);

    std::vector<BlockHighlightRecord> pending_;
    std::vector<BlockHighlightRecord> published_;
    std::size_t scan_cursor_{};
    std::size_t validation_cursor_{};
    std::size_t published_count_{};
    bool validation_complete_{true};
    bool validation_mode_{};
    bool dirty_{};
};

}
