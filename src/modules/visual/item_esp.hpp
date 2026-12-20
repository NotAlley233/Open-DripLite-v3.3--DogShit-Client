#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace opendrip {

enum class DroppedItemCategory {
    diamond,
    emerald,
    iron_ingot,
    gold_ingot,
    golden_apple,
    weapons,
    other,
    count,
};

struct DroppedItemCategoryConfig {
    bool enabled{};
    std::array<float, 3> rgb{};
};

using DroppedItemCategories = std::array<DroppedItemCategoryConfig, static_cast<std::size_t>(DroppedItemCategory::count)>;

struct DroppedItemConfig {
    std::int32_t range{};
    DroppedItemCategories categories{};
};

struct DroppedItemRange {
    std::int32_t setting{};
    std::array<double, 3> origin{};

    bool excludes(const std::array<double, 3>& position) const;
};

struct DroppedItemSample {
    std::array<double, 3> bounds_min{}, bounds_max{}, position{}, previous_position{};
    std::int32_t item_id{-1}, amount{}, age{};
    float phase{};
    bool weapon{}, bow{};
    std::optional<DroppedItemCategory> selected_category{};
};

class DroppedItemClassifier {
public:
    explicit DroppedItemClassifier(std::int32_t revision);
    std::optional<DroppedItemCategory> material(std::int32_t id) const;
    DroppedItemCategory category(const DroppedItemSample& item) const;

private:
    std::array<std::int32_t, 5> material_ids_;
};

struct DroppedItemRecord {
    std::array<double, 3> bounds_min{}, bounds_max{}, position{}, previous_position{};
    float age{}, phase{}, vertical_offset{}, previous_vertical_offset{};
    std::int32_t grouping_id{}, amount{};
    std::array<float, 3> rgb{};
    std::uint32_t label_color{};
    std::int32_t weight{1};
};

class DroppedItems {
public:
    bool needs_rebuild(std::int32_t player_age) const { return player_age != player_age_; }
    void update(std::int32_t player_age, std::int32_t revision, const std::array<double, 3>& range_origin,
                const std::vector<DroppedItemSample>& items, const DroppedItemConfig& config);
    std::vector<DroppedItemRecord>& records() { return records_; }
    const std::vector<DroppedItemRecord>& records() const { return records_; }

private:
    std::int32_t player_age_ = -1;
    std::vector<DroppedItemRecord> records_;
};

}
