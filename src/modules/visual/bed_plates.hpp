#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace opendrip {

using BedBlockPos = std::array<std::int32_t, 3>;

struct BedBlock {
    std::int32_t classified_id{};
    std::optional<std::uint32_t> fallback_argb{};
    std::optional<std::int32_t> shell_classified_id{};
};

struct BedMaterial {
    std::uint32_t category{}, argb{};
};

struct BedLabel {
    std::array<double, 3> position{};
    std::vector<BedMaterial> materials;
};

void order_bed_labels(std::vector<BedLabel>& labels, const std::array<double, 3>& player);

enum class BedBlockRead { classification, solidity, map_color };
enum class BedLabelPositionRead { publication, scan };

struct BedLabelWorld {
    void* context{};
    bool (*scan)(void*, std::int32_t chunk_x, std::int32_t chunk_z, std::int32_t sections,
                 std::int32_t world_min_y, std::vector<BedBlockPos>& append){};
    std::optional<BedBlock> (*block)(void*, BedBlockPos, BedBlockRead){};
    std::optional<std::int32_t> (*minimum_y)(void*){};
    std::optional<std::array<double, 3>> (*player_position)(void*, BedLabelPositionRead){};
};

class BedLabels {
public:
    void tick(std::int32_t player_age, const BedLabelWorld& world);
    void invalidate_frame();
    void clear();
    const std::vector<BedLabel>& labels() const { return labels_; }

private:
    bool revalidate_one(const BedLabelWorld& world);
    void revalidate(const BedBlockPos& candidate, const BedLabelWorld& world,
                    std::vector<BedLabel>& output, bool build_retired);

    std::vector<BedBlockPos> candidates_;
    std::vector<BedBlockPos> retired_candidates_;
    std::optional<BedBlockPos> retired_first_candidate_;
    std::vector<BedLabel> labels_;
    std::vector<BedLabel> staged_labels_;
    std::int32_t scan_cursor_{};
    std::size_t refresh_cursor_{};
    std::int32_t player_age_ = -1;
};

}
